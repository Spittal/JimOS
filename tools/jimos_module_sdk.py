#!/usr/bin/env python3
"""jimos: the JimOS SDK's command. Build, test and scaffold a JimOS module in its own folder, anywhere, with the SDK
alone (ADR 0020, docs/modules.md); play it in the simulator or on the unit; publish it to the registry. The SDK is what
`jimos sdk export DIR` writes (tools/jimos_sdk.py): this script lives in DIR/tools, DIR/bin/jimos runs it (through
tools/jimos_sdk_command.py). No JimOS source tree is needed.

usage:
  jimos module new NAME [--kind KIND] [DIR]
        a working module in DIR (default ./NAME): module.json, NAME.c (a descriptor, its callbacks, a line in the log
        through the log service), include/jim/engines/NAME.h, tests/test_NAME.c, CMakeLists.txt (for a JimOS tree's
        modules/). NAME: a C identifier in lower case. KIND is one of the types an author writes (docs/modules.md,
        "The manifest by type"):
          synth (the default)  a saw through a filter with an envelope
          drum                 the same on the drum channel
          effect               a tone control, a mix and a level: it passes its input
          input                the effect's code on the line input, as the input channel's source
          master               the effect's code as mixer mode's T2 page, on the master before its effects
          note                 a note effect: each note played, and a second note above it
          modulator            a triangle wave moving another module's parameter
          clock                the tempo's page and a click on each beat
          utility              a page in settings, with no audio
          synth-expression, drum-expression   the page on T2 that shows a channel's expression and asks for changes
        A multitrack, a mixer and a recorder have no scaffold: start from JimOS's own (modules/tape, mixer, recorder).
  jimos module build DIR [--sim-only]
        DIR/build/: the module file for the unit (ID-VERSION.jmod: compiled with the SDK's Blackfin toolchain, linked
        and checked by mkjmod: only the SDK's exports, no hardware, the stack), and the simulator's (ID-VERSION.sim.jmod:
        a host library in the same header). module.json is checked first (ADR 0016), then the moved-state check
        (ADR 0013; the SDK's test/support/moved.c, built with the module and run): a module that fails it is refused
        before either file is written. --sim-only: the simulator's file alone.
  jimos module test DIR [--update-goldens] [SESSION...]
        each DIR/tests/test_*.c built on this computer with the module's sources, the SDK's libraries and its test
        support ("support/test.h", "support/module_host.h"...; "jim/manifest.h": JIM_MANIFEST_<FOLDER>, what its
        module.json declares), and run. Then each session DIR/tests/ui/*.jss (all, or the SESSIONs named) in the
        SDK's simulator, against the goldens beside it (DIR/tests/ui/golden/; --update-goldens writes them: look at
        each PNG). A session finds the module installed among the test modules of the other kinds (the SDK's
        host/sim/jmod/test, a small module of each kind: tone the synth, hit the drum, reel the tape, desk the mixer,
        gain, feed...): the only one of its kind, it fills its kind's place and is its list's only row, and no other
        author's module can change what the session sees. A session whose first
        line is `boot seed none` has it alone; `boot seed bundled`: among JimOS's bundled set; any other module a
        session needs, it loads (`module load build:jmod/ID.jmod`).
  jimos module push DIR [--modules WATCH]
        the simulator's file into the folder the simulator watches (default: sdk.json's sim_modules, or DIR/sim-
        modules of this SDK): `jimos sim`, ui and screenshot play it, and a running one loads it at once
  jimos module remove ID [--modules WATCH]
        its file out of that folder again
  jimos module info DIR|FILE.jmod
        a module file's header (mkjmod info), or the folder's manifest

The simulator (the whole of JimOS on this computer, with what `push` put in its folder):
  jimos ui [--do "CMDS"]                      what is on screen as JSON, after the commands, then the log
  jimos screenshot OUT.png [--bezel] [--do "CMDS"]
  jimos sim [--store DIR]                     commands on stdin (platform/sim/main.c's), the folder watched
  jimos sim --record OUT.mp4 --do "CMDS" [--frameless]   a video with the sound, the unit drawn (needs ffmpeg)
        CMDS: `instrument synth NAME; down c4; wait 300ms; up c4; press synth; turn enc1 5`...

The unit, over USB (needs libusb: on a Mac `brew install libusb`, on Linux the libusb-1.0 package), running JimOS:
  jimos module push DIR --target device       into its RAM, now: loaded at once, gone at power-off
  jimos module install DIR --target device    into its storage's modules/ folder: loaded now and at every start;
                                           a privileged module asks for a yes first (--yes, -y answers it)
  jimos module remove ID --target device      its file out of that folder: the unit unloads it
  jimos log [--once | --for SECONDS]          the unit's log (your module's lines among it)
  jimos do "CMDS"                             keys and encoders: down c4, up c4, tap synth, turn enc1 5, wait 500
  jimos screenshot OUT.png --target device
  jimos watch [--no-screen]                   its screen in a window and its sound, live (macOS)
  jimos watch --record OUT.mp4 [--for SECONDS] [--do "CMDS"]   its screen and sound as a video (macOS)
  jimos record OUT.jss [--for SECONDS]        what you play on it as a session: jimos sim --script OUT.jss
        One user of the unit at a time: a claim taken by each command, kept 15 minutes (~/.cache/jimos). These are
        the developer commands to a running JimOS (SAFETY.md S5): they reach nothing else on the unit.

Sources: every DIR/*.c (not tests/), headers from DIR and DIR/include. The descriptor is the one `const jim_module`
the sources define. Exit status: 0 done, 1 a check or test failed, 2 bad usage or a build failure.

The registry (jimos.biz; tools/jimos_registry.py, `jimos login --help`):
  jimos login [--no-browser]                  this computer approved on the site, its token saved (~/.config/jimos)
  jimos login --token                         a token you already have (for CI), on stdin
  jimos logout | whoami                       forget the token; whose it is
  jimos publish DIR... [--source URL]         each module folder (built: DIR/build/) to the registry
  jimos yank|unyank ID VERSION [--reason TEXT]   a release out of the listings, or back in
"""
from __future__ import annotations

import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

SDK = Path(__file__).resolve().parent.parent
CONFIG = json.loads((SDK / "sdk.json").read_text()) if (SDK / "sdk.json").exists() else {}
BFIN_FLAGS = ["-mcpu=bf524-any", "-ffreestanding", "-fno-tree-loop-distribute-patterns", "-falign-functions=8", "-fno-split-paths",
              "-O3", "-DNDEBUG", "-std=c17", "-fcallgraph-info=su"]
WARNINGS = ["-Wall", "-Wextra", "-Wshadow", "-Wstrict-prototypes", "-Wmissing-prototypes"]


def tool(name: str):
    spec = importlib.util.spec_from_file_location(name, SDK / "tools" / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def say(text: str) -> None:
    print(f"jimos: {text}", flush=True)


def fail(text: str, status: int = 2) -> int:
    print(f"jimos: {text}", file=sys.stderr)
    return status


def run(cmd: list[str], cwd: Path | None = None) -> bool:
    done = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)
    if done.returncode != 0:
        sys.stderr.write(done.stdout + done.stderr)
    elif done.stderr.strip():
        sys.stderr.write(done.stderr)  # warnings
    return done.returncode == 0


def option(args: list[str], name: str, default: str | None = None) -> str | None:
    if name in args:
        i = args.index(name)
        if i + 1 >= len(args):
            raise SystemExit(fail(f"{name} needs a value"))
        return args[i + 1]
    return default


def positional(args: list[str]) -> list[str]:
    values = {option(args, o) for o in ("--kind", "--namespace", "--modules", "--sim", "--jmod", "--target")}
    return [a for a in args if not a.startswith("--") and a not in values]


# ---- a module's folder ----

def manifest_of(folder: Path) -> dict:
    path = folder / "module.json"
    try:
        m = json.loads(path.read_text())
    except (OSError, json.JSONDecodeError) as e:
        raise SystemExit(fail(f"{path}: {e}", 1))
    problems = tool("check_modules").check_manifest(m, None, "module.json")
    if m.get("abi") != CONFIG.get("abi"):
        problems.append(f"module.json: abi {m.get('abi')!r}, this SDK's JimOS is ABI {CONFIG.get('abi')}")
    if problems:
        raise SystemExit(fail("\n  ".join(["the manifest (ADR 0016, docs/modules.md):"] + problems), 1))
    return m


def sources(folder: Path) -> list[Path]:
    found = sorted(folder.glob("*.c"))
    if not found:
        raise SystemExit(fail(f"{folder}: no .c sources"))
    return found


def descriptor_name(folder: Path) -> str:
    names = []
    for c in sources(folder):
        names += re.findall(r"^const jim_module (\w+) = \{", c.read_text(errors="replace"), re.M)
    if len(names) != 1:
        raise SystemExit(fail(f"{folder}: one `const jim_module NAME = {{...}};` expected in its sources, found "
                              f"{len(names)}", 1))
    return names[0]


def includes(folder: Path) -> list[str]:
    return [f"-I{folder}", f"-I{folder / 'include'}", f"-I{SDK / 'include'}"]


# ---- build ----

def build_sim(folder: Path, m: dict) -> Path:
    """The simulator's module file: the module as a host library, in a .jmod header (mkjmod host)."""
    out = folder / "build" / "sim"
    out.mkdir(parents=True, exist_ok=True)
    entry = out / "entry.c"
    name = descriptor_name(folder)
    entry.write_text(f'/* Generated by jimos module build: the library\'s module (the simulator asks for it by this name). */\n'
                     f'#include "jim/module.h"\nextern const jim_module {name};\n'
                     f'const jim_module *jim_module_entry(void);\n'
                     f'const jim_module *jim_module_entry(void)\n{{\n    return &{name};\n}}\n')
    lib = out / f"{folder.name}.so"
    link = ["-undefined", "dynamic_lookup"] if sys.platform == "darwin" else ["-Wl,-Bsymbolic"]
    cc = CONFIG.get("host_cc", "cc")
    if not run([cc, "-std=c17", "-g", "-O1", "-fPIC", "-shared", *WARNINGS, *includes(folder),
                *map(str, sources(folder)), str(entry), *link, "-o", str(lib)]):
        raise SystemExit(fail("the host build failed"))
    jmod = folder / "build" / f"{m['id']}-{m['version']}.sim.jmod"
    mkjmod = tool("mkjmod")
    try:
        mkjmod.build_host(lib, jmod, m)
    except mkjmod.Refused as e:
        raise SystemExit(fail(f"refused: {e}", 1))
    return jmod


def build_unit(folder: Path, m: dict) -> tuple[Path, dict]:
    """The unit's module file: the Blackfin objects (with their call graphs), then mkjmod's link and checks."""
    out = folder / "build" / "bfin"
    out.mkdir(parents=True, exist_ok=True)
    gcc = str(SDK / CONFIG["toolchain"] / "bin" / "bfin-elf-gcc")  # DIR/toolchain (an absolute path stays one)
    if not Path(gcc).exists():
        raise SystemExit(fail(f"no Blackfin compiler at {gcc} (sdk.json's toolchain)"))
    objects = []
    for c in sources(folder):
        obj = out / (c.stem + ".obj")
        if not run([gcc, *BFIN_FLAGS, *WARNINGS, *includes(folder), "-c", str(c), "-o", str(obj)], cwd=out):
            raise SystemExit(fail(f"the Blackfin build of {c.name} failed"))
        objects.append(str(obj))
    mkjmod = tool("mkjmod")
    jmod = folder / "build" / f"{m['id']}-{m['version']}.jmod"
    try:
        return mkjmod.build_jmod(folder, jmod, out, m, None, m["version"], objects=objects)
    except mkjmod.Refused as e:
        raise SystemExit(fail(f"refused: {e}", 1))


def cmd_build(args: list[str]) -> int:
    names = positional(args)
    if len(names) != 1:
        return fail("usage: jimos module build DIR [--sim-only]")
    folder = Path(names[0]).resolve()
    m = manifest_of(folder)
    say(f"{m['id']} {m['version']} ({m['kind']}), from {folder}")
    if not moved_check(folder):
        return fail("refused: the moved-state check failed (ADR 0013: a module's state may be moved between process() "
                    "calls, so it holds no pointer into itself; the SDK's test/support/moved.c)", 1)
    sim = build_sim(folder, m)
    say(f"the simulator's: {sim}")
    if "--sim-only" in args:
        return 0
    if CONFIG.get("host_only"):
        return fail("this SDK was exported for the host alone (no stack table): --sim-only, or `jimos sdk export`")
    jmod, info = build_unit(folder, m)
    say(f"the unit's: {jmod}: {info['bytes']} bytes (code {info['code']}, rodata {info['rodata']}, data {info['data']}, "
        f"bss {info['bss']}), {len(info['imports'])} imports; stack: "
        + ", ".join(f"{k} {v}" for k, v in info["stack"].items()))
    caps = m.get("capabilities", [])
    say(f"capabilities: {', '.join(caps) if caps else 'none'}; " +
        ("PRIVILEGED: runs outside isolation (only for a kind that can't run isolated: docs/modules.md)"
         if m.get("privileged") is True else "runs isolated"))
    return 0


# ---- test ----

def host_link() -> list[str]:
    """The SDK's host libraries for a test program: the module host first (and the core it hosts), then the runner,
    then the libraries a module itself calls, whole and exported: a module the host installs from a file (a host
    library) finds the core's calls in the test's program, as jimos-sim's modules do in it."""
    lib = SDK / "host" / "lib"
    core = ["jim_ui", "jim_gfx", "jim_dsp"]
    if sys.platform == "darwin":
        whole = [f"-Wl,-force_load,{lib / f'lib{c}.a'}" for c in core]
    else:
        whole = ["-Wl,--whole-archive", *[str(lib / f"lib{c}.a") for c in core], "-Wl,--no-whole-archive", "-rdynamic"]
    return [f"-L{lib}", "-ljim_module_host", "-ljim_module_place", "-ljim_os", "-ljim_hal_none", "-ljim_runtime",
            "-ljim_scenarios",
            *whole, "-ljim_hal", "-lm", *([] if sys.platform == "darwin" else ["-ldl"])]


def test_includes(folder: Path) -> list[str]:
    """What a test includes beside the module's own: "support/..." and the runner's headers, and "jim/manifest.h"
    (JIM_MANIFEST_<FOLDER>: the module.json's requests word, as a JimOS tree's build writes for its modules)."""
    out = folder / "build" / "tests" / "include" / "jim"
    out.mkdir(parents=True, exist_ok=True)
    word = tool("mkjmod").requests_word(manifest_of(folder))
    name = re.sub(r"[^A-Z0-9]", "_", folder.name.upper())
    (out / "manifest.h").write_text(f"/* Generated by jimos module test: what {folder.name}'s module.json declares (for the "
                                    f"module host's jim_host_add). */\n#ifndef JIM_MANIFEST_H\n#define JIM_MANIFEST_H\n"
                                    f"#define JIM_MANIFEST_{name} 0x{word:08X}u\n#endif\n")
    support = SDK / "test"
    return [*includes(folder), f"-I{support}", f"-I{support / 'include'}", f"-I{out.parent}"]


def moved_check(folder: Path) -> bool:
    """The moved-state check (ADR 0013): the SDK's test/support/moved.c built with the module's sources, and run."""
    support = SDK / "test" / "support"
    out = folder / "build" / "tests"
    out.mkdir(parents=True, exist_ok=True)
    program = out / "moved"
    if not run([CONFIG.get("host_cc", "cc"), "-std=c17", "-g", "-DJIM_TEST_HOST", *WARNINGS, *includes(folder),
                f"-I{SDK / 'test'}", f"-DJIM_MOVED_MODULE={descriptor_name(folder)}", str(support / "moved.c"),
                *map(str, sources(folder)), str(support / "test.c"), str(support / "test_io_host.c"),
                f"-L{SDK / 'host' / 'lib'}", "-ljim_ui", "-ljim_gfx", "-ljim_hal", "-ljim_dsp", "-lm",
                "-o", str(program)]):
        return False
    done = subprocess.run([str(program)], capture_output=True, text=True)
    if done.returncode != 0:
        sys.stderr.write(done.stdout + done.stderr)
    return done.returncode == 0


def run_sessions(folder: Path, sim: Path, jmod: Path, module_id: str, update: bool, names: list[str]) -> int:
    """Each session in folder/tests/ui (or the named ones) in the simulator `sim`, the module's simulator file `jmod`
    installed with the test modules of every other kind (the set "tests": seed-tests.bin beside the simulator,
    without those of the module's own kind): the only one of its kind, the module fills its kind's place and is its
    list's only row, whatever its name (a list of modules is by name: ADR 0018), and the test modules fill the others. The file is in the store's modules folder too, so a
    session that names its own set (`boot seed tests|bundled|none`) finds the module installed, as a file put there
    in disk mode is, never overwritten by a set's copy of the same id. A fresh store a session. 0, or 1 if any
    failed."""
    sessions = sorted((folder / "tests" / "ui").glob("*.jss"))
    missing = set(names) - {s.stem for s in sessions}
    if missing:
        return fail(f"no session {', '.join(sorted(missing))} in {folder / 'tests' / 'ui'}", 2)
    if names:
        sessions = [s for s in sessions if s.stem in names]
    if not sessions:
        return 0
    import tempfile
    failed = 0
    tests = sim.parent / "seed-tests.bin"
    if not tests.exists():
        return fail(f"no test modules beside the simulator ({tests}): export the SDK again", 2)
    mkseed = tool("mkseed")
    mine = jmod.read_bytes()
    kind = mine[20:24]  # the header's kind (jim/modfile.h)
    among = mkseed.pack([(str(jmod), mine)]
                        + [("the set tests", f) for f in mkseed.unpack(tests.read_bytes()) if f[20:24] != kind])
    for session in sessions:
        with tempfile.TemporaryDirectory(prefix="jimos-session-") as store, \
                tempfile.TemporaryDirectory(prefix="jimos-session-seed-") as seed:
            (Path(store) / "modules").mkdir()
            shutil.copyfile(jmod, Path(store) / "modules" / f"{module_id}.jmod")
            (Path(seed) / "among.bin").write_bytes(among)
            done = subprocess.run([str(sim), "--store", store, "--seed", str(Path(seed) / "among.bin"), "--script",
                                   str(session.relative_to(folder))]
                                  + (["--update-goldens"] if update else []), cwd=folder, capture_output=True, text=True,
                                  env={**os.environ, "JIMOS_MODULE_FILE": str(jmod)})  # `module load self`
        ok = done.returncode == 0
        failed += not ok
        say(f"{session.relative_to(folder)}: {'passed' if ok else 'FAILED'}" + (" (goldens written)" if update and ok else ""))
        if not ok or update:
            sys.stdout.write("".join("     " + line + "\n" for line in done.stdout.splitlines()))
        if not ok:
            log = done.stderr.splitlines()[-10:]
            sys.stdout.write("".join("       " + line + "\n" for line in log))
            sys.stdout.flush()
    return 1 if failed else 0


def cmd_test(args: list[str]) -> int:
    names = positional(args)
    if not names:
        return fail("usage: jimos module test DIR [--update-goldens] [SESSION...]")
    folder = Path(names[0]).resolve()
    tests = sorted((folder / "tests").glob("test_*.c"))
    sessions = sorted((folder / "tests" / "ui").glob("*.jss"))
    if not tests and not sessions:
        say(f"{folder.name} has no tests (tests/test_<name>.c, tests/ui/<name>.jss)")
        return 0
    out = folder / "build" / "tests"
    out.mkdir(parents=True, exist_ok=True)
    cc = CONFIG.get("host_cc", "cc")
    support = SDK / "test"
    status = 0
    env = {**os.environ, "JIMOS_HOST_MODULES": str(SDK / "host" / "sim" / "jmod")}  # jim_host_install's folder
    for t in [] if names[1:] else tests:  # sessions named: only those
        program = out / t.stem
        if not run([cc, "-std=c17", "-g", "-DJIM_TEST_HOST", *WARNINGS, *test_includes(folder),
                    str(t), *map(str, sources(folder)), str(support / "support" / "test.c"),
                    str(support / "support" / "test_io_host.c"), *host_link(), "-o", str(program)]):
            status = 1
            say(f"{t.name}: didn't build")
            continue
        done = subprocess.run([str(program)], env=env)
        say(f"{t.name}: {'passed' if done.returncode == 0 else 'FAILED'}")
        status |= done.returncode != 0
    if sessions:
        m = manifest_of(folder)
        status |= run_sessions(folder, SDK / "host" / "sim" / "jimos-sim", build_sim(folder, m), m["id"],
                               "--update-goldens" in args, names[1:])
    return status


def cmd_sessions(args: list[str]) -> int:
    """A JimOS tree's own way in (tests/CMakeLists.txt's ctest for a module folder's sessions, tools/jimos_module.py):
    the sessions with the tree's simulator and the module file its build made, by the same code as `test`."""
    names = positional(args)
    sim, jmod = option(args, "--sim"), option(args, "--jmod")
    if not names or not sim or not jmod:
        return fail("usage: jimos module sessions DIR --sim JIMOS-SIM --jmod FILE.jmod [--update-goldens] [SESSION...]")
    folder = Path(names[0]).resolve()
    try:
        module_id = json.loads((folder / "module.json").read_text())["id"]  # checked by the tree's own build
    except (OSError, ValueError, KeyError) as e:
        return fail(f"{folder / 'module.json'}: {e}", 1)
    return run_sessions(folder, Path(sim).resolve(), Path(jmod).resolve(), module_id, "--update-goldens" in args,
                        names[1:])


# ---- push (the simulator), info ----

def cmd_push(args: list[str]) -> int:
    names = positional(args)
    if len(names) != 1:
        return fail("usage: jimos module push DIR [--modules WATCH]")
    folder = Path(names[0]).resolve()
    m = manifest_of(folder)
    sim = build_sim(folder, m)
    watch = Path(option(args, "--modules", CONFIG.get("sim_modules", str(SDK / "sim-modules"))))
    inside = (watch.resolve(), *watch.resolve().parents)
    if Path("/Volumes") in inside and Path(CONFIG.get("sim_modules", SDK)).resolve() not in inside:
        return fail(f"{watch} is on a mounted volume: the simulator's folder is this computer's (a unit in disk mode "
                    "is a volume, and no tool writes there)")
    watch.mkdir(parents=True, exist_ok=True)
    temp = watch / f".{m['id']}.jmod.part"
    shutil.copyfile(sim, temp)
    temp.replace(watch / f"{m['id']}.jmod")  # whole, at once: the simulator never reads half a file
    say(f"{m['id']}: in {watch}: a `jimos sim` watching it loads it at its next frame")
    return 0


def built_for_unit(folder: Path) -> Path:
    """`build` (both files), then the unit's file's path."""
    if cmd_build([str(folder)]) != 0:
        raise SystemExit(2)
    m = manifest_of(folder)
    return folder / "build" / f"{m['id']}-{m['version']}.jmod"


def target(args: list[str]) -> str:
    where = option(args, "--target", "sim")
    if where not in ("sim", "device"):
        raise SystemExit(fail("--target sim or device"))
    return where


def cmd_push_any(args: list[str]) -> int:
    """push: to the simulator's folder (cmd_push), or with --target device into the unit's RAM (the loader's)."""
    if target(args) == "sim":
        return cmd_push([a for a in args if a not in ("--target", "sim")])
    names = positional(args)
    if len(names) != 1:
        return fail("usage: jimos module push DIR --target device")
    return tool("jimos_module_loader").push_device(built_for_unit(Path(names[0]).resolve()), args)


def cmd_install(args: list[str]) -> int:
    names = positional(args)
    if len(names) != 1 or target(args) != "device":
        return fail("usage: jimos module install DIR --target device")
    return tool("jimos_module_loader").install(built_for_unit(Path(names[0]).resolve()), args)


def cmd_remove(args: list[str]) -> int:
    names = positional(args)
    if len(names) != 1:
        return fail("usage: jimos module remove ID [--target device] [--modules WATCH]")
    if target(args) == "device":
        return tool("jimos_module_loader").remove(names[0], args)
    watch = Path(option(args, "--modules", CONFIG.get("sim_modules", str(SDK / "sim-modules"))))
    gone = watch / f"{names[0]}.jmod"
    if not gone.exists():
        return fail(f"no {gone.name} in {watch}", 1)
    gone.unlink()
    say(f"{names[0]}: out of {watch}")
    return 0


def jimos(verb: str):
    """ui, screenshot, sim, watch, log, do: JimOS's own command (DIR/tools/jimos.py), with this SDK's simulator."""
    return lambda args: tool("jimos").main(["jimos", verb, *args])


def cmd_info(args: list[str]) -> int:
    names = positional(args)
    if len(names) != 1:
        return fail("usage: jimos module info DIR|FILE.jmod")
    if names[0].endswith(".jmod"):
        return tool("mkjmod").main(["mkjmod", "info", names[0]])
    m = manifest_of(Path(names[0]).resolve())
    print(json.dumps(m, indent=2))
    return 0


# ---- new ----

def cmd_new(args: list[str]) -> int:
    names = positional(args)
    kind = option(args, "--kind", "synth")
    if kind in NO_SCAFFOLD:
        return fail(f"no scaffold for a {kind}: {NO_SCAFFOLD[kind]} (docs/modules.md, \"The manifest by type\")")
    if not names or len(names) > 2 or kind not in SCAFFOLDS:
        return fail(f"usage: jimos module new NAME [--kind KIND] [--namespace PREFIX] [DIR]\n  KIND: {', '.join(SCAFFOLDS)}")
    name = names[0]
    if not re.fullmatch(r"[a-z][a-z0-9_]{0,11}", name):
        return fail("NAME: a C identifier in lower case, at most 12 characters (it is shown on screen)")
    folder = Path(names[1] if len(names) == 2 else name).resolve()
    if folder.exists() and any(folder.iterdir()):
        return fail(f"{folder} exists and isn't empty")
    # Its id under the signed-in account's namespace (biz.jimos.<login>, `jimos login`), so it can be published as
    # it is; --namespace picks another; not signed in, com.example, to change before publishing.
    prefix = option(args, "--namespace", None)
    who = None if prefix else tool("jimos_registry").identity()
    if prefix and not re.fullmatch(r"[a-z][a-z0-9-]*(\.[a-z0-9_-]+)+", prefix):
        return fail("--namespace: a reverse-DNS prefix, like biz.jimos.you or com.example")
    prefix = prefix or (who[1] if who else "com.example")
    files = scaffold(name, kind, prefix, who[0] if who else "you")
    for rel, text in files.items():
        path = folder / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
    say(f"{'an' if kind[0] in 'aeio' else 'a'} {kind} called {name} ({prefix}.{name.replace('_', '-')}) in {folder}:")
    for rel in files:
        print(f"  {rel}")
    if os.environ.get("JIMOS_MODULE_FROM") == "tree":  # `jimos module new` in a JimOS checkout (tools/jimos_module.py)
        print(f"next: jimos module build {folder}    (then: jimos module push {folder} --target sim, test, install)")
    else:  # the SDK's own command, bin/jimos
        print(f"next: jimos module build {folder}    (then: jimos module test {folder}, jimos module push {folder}; "
              "the unit's file is in its build/)")
    return 0


def filled(template: str, kind: str, changes: tuple, name: str, module_id: str) -> str:
    """A template as one kind's file: the kind's changes ((old, new) pairs: what makes a template several kinds share
    this kind's), then the module's name."""
    for old, new in changes:
        if old not in template:
            raise SystemExit(f"the scaffold's template for {kind} changed: update its changes ({old!r} isn't there)")
        template = template.replace(old, new)
    return template.replace("NAME_UPPER", name.upper()).replace("NAME_ID", module_id).replace("NAME", name)


def scaffold(name: str, kind: str, prefix: str = "com.example", author: str = "you") -> dict[str, str]:
    upper = name.upper()
    s = SCAFFOLDS[kind]
    module_id = f"{prefix}.{name.replace('_', '-')}"
    manifest = {
        "schema": 1, "id": module_id, "version": "0.1.0", "kind": kind, "abi": CONFIG.get("abi", 1), "name": name,
        "description": s["about"], "license": "MIT", "authors": [author], "capabilities": list(s["capabilities"]),
    }
    params = ", ".join(f"{upper}_PARAM_{p}" for p in s["params"])
    enum = f"\nenum {{ {params} }}; /* its parameters: the encoders, blue first */\n" if params else ""
    header = f"""/* {name}: a JimOS {kind} module. */
#ifndef JIM_ENGINES_{upper}_H
#define JIM_ENGINES_{upper}_H

#include "jim/module.h"
{enum}
extern const jim_module jim_engine_{name};

#endif
"""
    source = filled(s["source"], kind, s.get("changes", ()), name, module_id)
    test = filled(s["test"], kind, s.get("test_changes", ()), name, module_id)
    cmake = f"""# {name} (docs/modules.md): in a JimOS tree's modules/{name}/, built and tested with the rest. Outside one, the SDK
# builds it without this file: jimos module build DIR (or the SDK's bin/jimos module build DIR).
add_library(jim_engine_{name} STATIC {name}.c)
target_include_directories(jim_engine_{name} PUBLIC include)
target_link_libraries(jim_engine_{name} PUBLIC jim_engine_api jim_dsp jim_gfx jim_ui)

jim_module_test(test_{name} tests/test_{name}.c LIBS jim_engine_{name} jim_ui jim_gfx)
"""
    return {"module.json": json.dumps(manifest, indent=2) + "\n", f"{name}.c": source,
            f"include/jim/engines/{name}.h": header, f"tests/test_{name}.c": test, "CMakeLists.txt": cmake,
            ".gitignore": "build/\n"}


SYNTH = r'''/*
 * NAME: a JimOS synth, from `jimos module new` (docs/modules.md, "Your first module"). Yours to change.
 *
 * One voice, the last note held: a band-limited saw (jim/dsp/osc.h) through a lowpass filter (jim/dsp/svf.h),
 * shaped by an envelope (jim/dsp/env.h) ticked every TICK frames. Fixed point throughout (jim/dsp/fixed.h): no
 * floating point, no heap. Its page is the UI kit's blocks with a picture (visual) and the cutoff in words (show); it
 * says hello in JimOS's log (config->log, the capability "log" in module.json).
 *
 * Its envelope is its own. To play by the channel's expression instead (T2: the envelope, play mode, glide, velocity,
 * the voices, per-note expression), as JimOS's instruments do (docs/modules.md, "The services", expression;
 * modules/fabric is the shortest):
 *   - module.json: "expression" in "capabilities";
 *   - the state: a jim_voices (jim/dsp/voice.h), a jim_expression_reader, and per voice its oscillator;
 *   - init: jim_voices_init, then jim_expression_open(&s->style, config->expression);
 *   - handle_event: if jim_expression_changed(&s->style), JIM_EXPRESSION_FOLLOW(&s->shared, s->style.state);
 *     notes to jim_voices_note_on_id / jim_voices_note_off_id, JIM_EVENT_BEND to jim_voices_bend;
 *   - process: every 32 frames jim_voices_tick, then for each active voice jim_voice_tick (its level) times its
 *     velocity, and its increment (`moved` says it changed);
 *   - a drum instead: a jim_drum_env_shape, jim_drum_env_follow, and a jim_drum_env each voice (jim/dsp/drum_env.h).
 */
#include "jim/engines/NAME.h"

#include "jim/dsp/env.h"
#include "jim/dsp/osc.h"
#include "jim/dsp/pitch.h"
#include "jim/dsp/svf.h"
#include "jim/gfx.h"
#include "jim/path.h"
#include "jim/ui.h"

#define TICK 32u                       /* frames an envelope step: 1378 a second */
#define CUTOFF_LOW (36 * JIM_PITCH_SEMITONE) /* the filter's range, as a pitch: C2 to F#9 */
#define CUTOFF_SPAN (90 * JIM_PITCH_SEMITONE)

typedef struct NAME_state {
    const jim_log_service *log; /* the core's table (not into this state): kept from init */
    jim_osc osc;
    q31 tail[JIM_OSC_TAIL]; /* its last samples, unfinished: the next pass's first (osc.h) */
    jim_svf filter;
    jim_svf_coefs coefs;
    jim_adsr env;
    jim_adsr_shape shape;
    q31 level;          /* the envelope now */
    uint32_t tick_left; /* frames to its next step */
    uint8_t note;       /* held, or 0 */
    q15 values[JIM_ENCODERS];
} NAME_state;

static void set(NAME_state *s, unsigned p, q15 v)
{
    v = v < 0 ? 0 : v;
    s->values[p] = v;
    if (p == NAME_UPPER_PARAM_CUTOFF || p == NAME_UPPER_PARAM_RESONANCE) {
        const int32_t pitch = CUTOFF_LOW + (int32_t)((uint32_t)s->values[NAME_UPPER_PARAM_CUTOFF] * CUTOFF_SPAN / Q15_MAX);
        s->coefs = jim_svf_design(pitch, jim_svf_damping(s->values[NAME_UPPER_PARAM_RESONANCE]));
    } else if (p == NAME_UPPER_PARAM_RELEASE) { /* each step 1 - 2^-k of the last: 0.1 s to 14 s to -80 dB */
        s->shape.release_coef = Q31_MAX - (q31)((1u << 27) >> (v >> 12));
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    NAME_state *s = state;
    s->log = config->log;
    s->shape.attack_step = Q31_MAX / 8;            /* 8 steps: 6 ms */
    s->shape.decay_coef = Q31_MAX - (Q31_MAX >> 7);
    s->shape.sustain = Q31_MAX / 10 * 7;
    for (unsigned p = 0; p < JIM_ENCODERS; p++) {
        set(s, p, jim_engine_NAME.params[p].initial);
    }
    jim_log(s->log, JIM_LOG_INFO, "hello from NAME");
}

static void handle_event(void *state, const jim_event *event)
{
    NAME_state *s = state;
    switch (event->type) {
    case JIM_EVENT_NOTE_ON:
        s->note = event->note;
        jim_osc_tune(&s->osc, jim_pitch_increment(event->note * JIM_PITCH_SEMITONE));
        jim_adsr_gate_on(&s->env);
        break;
    case JIM_EVENT_NOTE_OFF:
        if (event->note == s->note) {
            s->note = 0;
            jim_adsr_gate_off(&s->env);
        }
        break;
    case JIM_EVENT_STOP:
        s->note = 0;
        jim_adsr_gate_off(&s->env);
        break;
    case JIM_EVENT_PARAM:
        if (event->param < JIM_ENCODERS) {
            set(s, event->param, event->value);
        }
        break;
    default: /* every event it doesn't know: ignored, as the ABI asks */
        break;
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    (void)in_left;
    (void)in_right;
    NAME_state *s = state;
    jim_svf filter = s->filter; /* in locals around the loop (svf.h) */
    const jim_svf_coefs coefs = s->coefs;
    const q15 gain = s->values[NAME_UPPER_PARAM_LEVEL];
    for (uint32_t done = 0, span; done < frames; done += span) { /* up to the envelope's next step at a time */
        if (s->tick_left == 0) {
            s->level = jim_adsr_tick(&s->env, &s->shape);
            s->tick_left = TICK;
        }
        span = frames - done < s->tick_left ? frames - done : s->tick_left;
        s->tick_left -= span;
        q31 saw[TICK + JIM_OSC_TAIL];
        jim_osc_begin(saw, s->tail, span);
        if (s->env.stage != JIM_ADSR_IDLE) {
            jim_saw_add(saw, &s->osc, 0, Q15_MAX, span);
            jim_osc_advance(&s->osc, span);
        }
        jim_osc_end(s->tail, saw, span);
        for (uint32_t n = 0; n < span; n++) {
            const q31 out = q31_mul_q15(q31_mul_q31(jim_svf_lowpass(&filter, &coefs, saw[n]), s->level), gain);
            out_left[done + n] = out;
            out_right[done + n] = out;
        }
    }
    s->filter = filter;
}

/* The page's picture: a saw, as bright as the envelope is open, its teeth rounded as the cutoff falls. */
static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const NAME_state *s = state;
    const int teeth = 3, w = (x1 - x0) * JIM_SUB / teeth, top = (y0 + 6) * JIM_SUB, bottom = (y1 - 6) * JIM_SUB;
    const int soft = (Q15_MAX - s->values[NAME_UPPER_PARAM_CUTOFF]) * (w / 2) / Q15_MAX;
    jim_path p;
    jim_path_begin(&p, 0, 0);
    jim_move(&p, x0 * JIM_SUB, bottom);
    for (int i = 0; i < teeth; i++) {
        const int x = x0 * JIM_SUB + i * w;
        jim_curve_to(&p, x + w - soft, bottom - (bottom - top) / 2, x + w, top + soft / 4, x + w, top);
        jim_line_to(&p, x + w, bottom);
    }
    jim_style st = JIM_STYLE(jim_ui_encoder_colour(JIM_ENCODER_1));
    st.alpha = 96 + (int)(s->level >> 23); /* 96..351, so at least faint */
    st.alpha = st.alpha > 256 ? 256 : st.alpha;
    jim_stroke(canvas, &p, &st);
}

/* The cutoff as the note it sits on ("c5"); the rest the host's way (0-100). */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    static const char *const names[12] = { "c", "c#", "d", "d#", "e", "f", "f#", "g", "g#", "a", "a#", "b" };
    const NAME_state *s = state;
    if (param != NAME_UPPER_PARAM_CUTOFF || max < 8u) {
        return -2;
    }
    const q15 v = s->values[param];
    const int note = (CUTOFF_LOW + (int32_t)((uint32_t)v * CUTOFF_SPAN / Q15_MAX)) / JIM_PITCH_SEMITONE;
    char octave[12];
    jim_decimal(octave, note / 12 - 1);
    jim_str_copy(text, (int)max, names[note % 12]);
    jim_str_append(text, (int)max, octave);
    return (int)((int32_t)v * 1000 / Q15_MAX);
}

const jim_module jim_engine_NAME = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = "NAME_ID",
    .name = "NAME",
    .state_size = sizeof(NAME_state),
    .state_align = _Alignof(NAME_state),
    .params = {
        [NAME_UPPER_PARAM_CUTOFF] = { "cutoff", 20000 },
        [NAME_UPPER_PARAM_RESONANCE] = { "resonance", 8000 },
        [NAME_UPPER_PARAM_RELEASE] = { "release", 12000 },
        [NAME_UPPER_PARAM_LEVEL] = { "level", 20000 },
    },
    .help = { "a saw through a lowpass, one voice" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .visual = visual,
    .show = show,
};
'''

EFFECT = r'''/*
 * NAME: a JimOS effect, from `jimos module new` (docs/modules.md, "Your first module"). Yours to change.
 *
 * Per channel: a one-pole lowpass (tone: open at the top), mixed with the dry input (mix), then a level (unity at
 * half) and a balance. As it starts (tone open, mix full, level half, balance centred) it passes its input as it
 * came, nearly bit for bit. Fixed point throughout (jim/dsp/fixed.h): no floating point, no heap. Its page is the UI
 * kit's blocks with a picture (visual) and the level in words (show); it says hello in JimOS's log (config->log, the
 * capability "log" in module.json).
 */
#include "jim/engines/NAME.h"

#include "jim/gfx.h"
#include "jim/path.h"
#include "jim/ui.h"

#define TONE_DARK 1500 /* the lowpass's coefficient at tone 0: a corner near 330 Hz */

typedef struct NAME_state {
    const jim_log_service *log; /* the core's table (not into this state): kept from init */
    q31 lowpass[2];             /* left, right */
    q31 peak;                   /* the loudest output since the picture last looked, for the picture */
    q15 values[JIM_ENCODERS];
} NAME_state;

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    NAME_state *s = state;
    s->log = config->log;
    for (unsigned p = 0; p < JIM_ENCODERS; p++) {
        s->values[p] = jim_engine_NAME.params[p].initial;
    }
    jim_log(s->log, JIM_LOG_INFO, "hello from NAME");
}

static void handle_event(void *state, const jim_event *event)
{
    NAME_state *s = state;
    if (event->type == JIM_EVENT_PARAM && event->param < JIM_ENCODERS) {
        s->values[event->param] = event->value < 0 ? 0 : event->value;
    }
}

/* One channel. `in` may be null (the slot has no input) or `out` itself (in place): each frame read before written. */
static q31 channel(q31 *lowpass, const q31 *in, q31 *out, uint32_t frames, q15 tone, q31 mix, q15 gain)
{
    q31 lp = *lowpass, peak = 0;
    for (uint32_t n = 0; n < frames; n++) {
        const q31 x = in ? in[n] : 0;
        lp = tone == Q15_MAX ? x : q31_add_sat(lp, q31_mul_q15(q31_sub_sat(x, lp), tone)); /* the top: open */
        const q31 y = q31_mul_q15(q31_crossfade(x, lp, mix), gain);
        const q31 loud = q31_add_sat(y, y); /* the level's unity is at half: 2 x gain */
        out[n] = loud;
        const q31 a = loud < 0 ? (loud == Q31_MIN ? Q31_MAX : -loud) : loud;
        peak = a > peak ? a : peak;
    }
    *lowpass = lp;
    return peak;
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    NAME_state *s = state;
    const q15 tone = (q15)(TONE_DARK + (int32_t)s->values[NAME_UPPER_PARAM_TONE] * (Q15_MAX - TONE_DARK) / Q15_MAX);
    const q31 mix = q15_to_q31(s->values[NAME_UPPER_PARAM_MIX]);
    const q15 level = s->values[NAME_UPPER_PARAM_LEVEL];
    const int32_t balance = s->values[NAME_UPPER_PARAM_BALANCE] - 16384; /* -16384 left .. 16383 right */
    const q15 left = balance > 0 ? (q15)((int32_t)level * (16384 - balance) / 16384) : level;
    const q15 right = balance < 0 ? (q15)((int32_t)level * (16384 + balance) / 16384) : level;
    const q31 pl = channel(&s->lowpass[0], in_left, out_left, frames, tone, mix, left);
    const q31 pr = channel(&s->lowpass[1], in_right, out_right, frames, tone, mix, right);
    const q31 p = pl > pr ? pl : pr;
    s->peak = p > s->peak ? p : s->peak - (s->peak >> 3); /* falls back slowly between looks */
}

/* The page's picture: a level line across, as high as the sound is loud, tilted by the balance. */
static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const NAME_state *s = state;
    const int h = (y1 - y0 - 8) * JIM_SUB, base = (y1 - 4) * JIM_SUB;
    const int lift = (int)((s->peak >> 16) * h / 32768);
    const int tilt = (s->values[NAME_UPPER_PARAM_BALANCE] - 16384) * (h / 4) / 16384;
    jim_path p;
    jim_path_begin(&p, 0, 0);
    jim_move(&p, x0 * JIM_SUB, base - lift + tilt);
    jim_line_to(&p, x1 * JIM_SUB, base - lift - tilt);
    jim_style st = JIM_STYLE(jim_ui_encoder_colour(JIM_ENCODER_3));
    jim_stroke(canvas, &p, &st);
    jim_fill(canvas, x0, y1 - 4, x1, y1 - 3, JIM_UI_DIM);
}

/* The level in words ("x1.0"); the rest the host's way (0-100). */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const NAME_state *s = state;
    if (param != NAME_UPPER_PARAM_LEVEL || max < 8u) {
        return -2;
    }
    const int32_t tenths = ((int32_t)s->values[param] * 20 + Q15_MAX / 2) / Q15_MAX; /* 0..20: x0.0 .. x2.0, rounded */
    char whole[12], tenth[12];
    jim_decimal(whole, tenths / 10);
    jim_decimal(tenth, tenths % 10);
    jim_str_copy(text, (int)max, "x");
    jim_str_append(text, (int)max, whole);
    jim_str_append(text, (int)max, ".");
    jim_str_append(text, (int)max, tenth);
    return (int)((int32_t)s->values[param] * 1000 / Q15_MAX);
}

const jim_module jim_engine_NAME = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_EFFECT,
    .listed = { 0, 0, NAME_UPPER_PARAM_MIX + 1u }, /* the effects list shows its mix, on white */
    .id = "NAME_ID",
    .name = "NAME",
    .state_size = sizeof(NAME_state),
    .state_align = _Alignof(NAME_state),
    .params = {
        [NAME_UPPER_PARAM_TONE] = { "tone", Q15_MAX },
        [NAME_UPPER_PARAM_MIX] = { "mix", Q15_MAX },
        [NAME_UPPER_PARAM_LEVEL] = { "level", 16384 },
        [NAME_UPPER_PARAM_BALANCE] = { "balance", 16384 },
    },
    .help = { "a tone control, a mix and a level" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .visual = visual,
    .show = show,
};
'''

SYNTH_TEST = r'''/*
 * NAME's tests (docs/modules.md, "Testing"): run on this computer with `jimos module test DIR`. A note makes a sound,
 * the same whatever the host's block size, and silence after its release.
 */
#include "jim/engines/NAME.h"
#include "support/test.h"

#define FRAMES 22050u

static uint64_t memory[256];

static void *fresh(void)
{
    CHECK(jim_engine_NAME.state_size <= sizeof memory);
    for (uint32_t i = 0; i < sizeof memory / sizeof memory[0]; i++) {
        memory[i] = 0;
    }
    const jim_module_config config = { .max_frames = 64u }; /* no log here: jim_log checks for null */
    jim_engine_NAME.init(memory, &config);
    return memory;
}

/* A note held for half the frames, the rest after it: the output's hash, in blocks of `block` frames. */
static uint32_t render(uint32_t block, q31 *peak)
{
    static q31 left[64], right[64];
    void *s = fresh();
    const jim_event on = { 0, JIM_EVENT_NOTE_ON, 60, 100, 0, 0 }, off = { 0, JIM_EVENT_NOTE_OFF, 60, 0, 0, 0 };
    jim_engine_NAME.handle_event(s, &on);
    uint32_t hash = TEST_HASH_START;
    *peak = 0;
    for (uint32_t done = 0; done < FRAMES;) {
        if (done == FRAMES / 2) { /* the note-off at its frame: a block is split there, as the host does */
            jim_engine_NAME.handle_event(s, &off);
        }
        uint32_t n = block;
        n = done < FRAMES / 2 && done + n > FRAMES / 2 ? FRAMES / 2 - done : n;
        n = done + n > FRAMES ? FRAMES - done : n;
        jim_engine_NAME.process(s, 0, 0, left, right, n);
        hash = test_hash_stereo(hash, left, right, n);
        for (uint32_t i = 0; i < n && done < FRAMES / 2; i++) {
            *peak = left[i] > *peak ? left[i] : *peak;
        }
        done += n;
    }
    return hash;
}

static void a_note_sounds(void)
{
    q31 peak;
    (void)render(64, &peak);
    CHECK(peak > Q31_MAX / 100); /* above -40 dBFS */
}

static void block_size_invariance(void)
{
    q31 peak;
    const uint32_t whole = render(64, &peak);
    CHECK_EQ_I(render(49, &peak), whole);
    CHECK_EQ_I(render(1, &peak), whole);
}

static void silent_after_release(void)
{
    static q31 left[64], right[64];
    void *s = fresh();
    const jim_event on = { 0, JIM_EVENT_NOTE_ON, 48, 100, 0, 0 }, off = { 0, JIM_EVENT_NOTE_OFF, 48, 0, 0, 0 };
    const jim_event fast = { 0, JIM_EVENT_PARAM, 0, 0, NAME_UPPER_PARAM_RELEASE, 0 };
    jim_engine_NAME.handle_event(s, &fast);
    jim_engine_NAME.handle_event(s, &on);
    for (int i = 0; i < 20; i++) {
        jim_engine_NAME.process(s, 0, 0, left, right, 64);
    }
    jim_engine_NAME.handle_event(s, &off);
    for (int i = 0; i < 200; i++) { /* 0.3 s */
        jim_engine_NAME.process(s, 0, 0, left, right, 64);
    }
    for (int i = 0; i < 64; i++) {
        CHECK_EQ_I(left[i], 0);
    }
}

int main(void)
{
    RUN(a_note_sounds);
    RUN(block_size_invariance);
    RUN(silent_after_release);
    return test_summary();
}
'''

EFFECT_TEST = r'''/*
 * NAME's tests (docs/modules.md, "Testing"): run on this computer with `jimos module test DIR`. As it starts it passes
 * its input; the tone darkens it; the output is the same whatever the host's block size.
 */
#include "jim/engines/NAME.h"
#include "jim/dsp/osc_sine.h"
#include "support/test.h"

static uint64_t memory[64];

static void *fresh(void)
{
    CHECK(jim_engine_NAME.state_size <= sizeof memory);
    for (uint32_t i = 0; i < sizeof memory / sizeof memory[0]; i++) {
        memory[i] = 0;
    }
    const jim_module_config config = { .max_frames = 64u }; /* no log here: jim_log checks for null */
    jim_engine_NAME.init(memory, &config);
    return memory;
}

/* A 1 kHz sine at -6 dBFS, frames [at, at + n) */
static void sine(q31 *out, uint32_t at, uint32_t n)
{
    const uint32_t increment = 97391549u; /* 2^32 x 1000 / 44100 */
    for (uint32_t i = 0; i < n; i++) {
        out[i] = jim_sine_at((at + i) * increment) >> 1;
    }
}

static void passes_its_input(void)
{
    static q31 in[64], left[64], right[64];
    void *s = fresh();
    for (uint32_t at = 0; at < 4410; at += 64) {
        sine(in, at, 64);
        jim_engine_NAME.process(s, in, in, left, right, 64);
        for (uint32_t i = 0; i < 64; i++) {
            const q31 d = left[i] - in[i];
            CHECK((d < 0 ? -d : d) < 8); /* within a few LSB */
            CHECK_EQ_I(right[i], left[i]);
        }
    }
}

static void the_tone_darkens(void)
{
    static q31 in[64], left[64], right[64];
    void *s = fresh();
    const jim_event dark = { 0, JIM_EVENT_PARAM, 0, 0, NAME_UPPER_PARAM_TONE, 0 };
    jim_engine_NAME.handle_event(s, &dark);
    q31 peak = 0;
    for (uint32_t at = 0; at < 4410; at += 64) {
        sine(in, at, 64);
        jim_engine_NAME.process(s, in, in, left, right, 64);
        for (uint32_t i = 0; i < 64 && at > 2000; i++) {
            peak = left[i] > peak ? left[i] : peak;
        }
    }
    CHECK(peak < (Q31_MAX >> 1) / 2); /* 1 kHz three times above the corner: under half */
}

static uint32_t render(uint32_t block)
{
    static q31 in[64], left[64], right[64];
    void *s = fresh();
    const jim_event dark = { 0, JIM_EVENT_PARAM, 0, 0, NAME_UPPER_PARAM_TONE, 9000 };
    jim_engine_NAME.handle_event(s, &dark);
    uint32_t hash = TEST_HASH_START;
    for (uint32_t at = 0; at + block <= 64u * 49u; at += block) {
        sine(in, at, block);
        jim_engine_NAME.process(s, in, in, left, right, block);
        hash = test_hash_stereo(hash, left, right, block);
    }
    return hash;
}

static void block_size_invariance(void)
{
    CHECK_EQ_I(render(49), render(64)); /* 3136 frames either way */
}

int main(void)
{
    RUN(passes_its_input);
    RUN(the_tone_darkens);
    RUN(block_size_invariance);
    return test_summary();
}
'''


NOTE = r'''/*
 * NAME: a JimOS note effect, from `jimos module new --kind note` (docs/modules.md, "Your first module"). Yours to
 * change.
 *
 * A note effect sits between the keys and its channel's instrument (the sequencer key): the notes played reach
 * handle_event(), and once a chunk the core asks notes() for the notes the instrument is to play, each at a frame of
 * the chunk. What it doesn't give isn't played. This one gives every note as it came, with a second note `interval`
 * semitones above it (blue: 0 to 12). It makes no sound itself, so it has no process(); the encoders it doesn't
 * name are unused. It says hello in JimOS's log (config->log, the capability "log" in module.json).
 */
#include "jim/engines/NAME.h"

#include "jim/gfx.h"

#define PENDING 8u /* notes played since the last chunk, at most: more are dropped */

typedef struct NAME_state {
    const jim_log_service *log; /* the core's table (not into this state): kept from init */
    jim_event pending[PENDING]; /* played, not yet given */
    uint32_t count;
    uint8_t interval;   /* semitones, 0 to 12 */
    uint8_t above[128]; /* each key's second note + 1 while it sounds (0: none), so its note-off finds it */
} NAME_state;

static uint8_t interval_of(q15 value)
{
    return (uint8_t)(((value < 0 ? 0 : value) * 12 + Q15_MAX / 2) / Q15_MAX);
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    NAME_state *s = state;
    s->log = config->log;
    s->interval = interval_of(jim_engine_NAME.params[NAME_UPPER_PARAM_INTERVAL].initial);
    jim_log(s->log, JIM_LOG_INFO, "hello from NAME");
}

static void handle_event(void *state, const jim_event *event)
{
    NAME_state *s = state;
    if ((event->type == JIM_EVENT_NOTE_ON || event->type == JIM_EVENT_NOTE_OFF) && s->count < PENDING) {
        s->pending[s->count++] = *event;
    } else if (event->type == JIM_EVENT_PARAM && event->param == NAME_UPPER_PARAM_INTERVAL) {
        s->interval = interval_of(event->value);
    } else if (event->type == JIM_EVENT_STOP) { /* all notes off: the core has silenced the instrument */
        s->count = 0;
        for (unsigned i = 0; i < 128u; i++) {
            s->above[i] = 0;
        }
    }
}

/* Once a chunk of `frames` frames: up to `max` events for the instrument, in order of `frame` (an offset into the
 * chunk). Here all at its first frame. */
static uint32_t notes(void *state, uint32_t frames, jim_event *out, uint32_t max)
{
    (void)frames;
    NAME_state *s = state;
    uint32_t n = 0;
    for (uint32_t i = 0; i < s->count && n + 2u <= max; i++) {
        jim_event e = s->pending[i];
        const uint8_t key = e.note & 127u;
        e.frame = 0;
        out[n++] = e;
        if (e.type == JIM_EVENT_NOTE_ON && s->interval && key + s->interval < 128u) {
            s->above[key] = (uint8_t)(key + s->interval + 1u);
        } else if (e.type == JIM_EVENT_NOTE_ON || !s->above[key]) {
            continue; /* no second note to start or to end */
        }
        e.note = (uint8_t)(s->above[key] - 1u);
        e.value = 0; /* the note played keeps its id (an MPE controller's); the one made here has none */
        out[n++] = e;
        s->above[key] = e.type == JIM_EVENT_NOTE_ON ? s->above[key] : 0u;
    }
    s->count = 0;
    return n;
}

/* The interval in words ("7 st"); the other blocks the host's way. */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const NAME_state *s = state;
    if (param != NAME_UPPER_PARAM_INTERVAL || max < 8u) {
        return -2;
    }
    char n[12];
    jim_decimal(n, s->interval);
    jim_str_copy(text, (int)max, n);
    jim_str_append(text, (int)max, " st");
    return s->interval * 1000 / 12;
}

const jim_module jim_engine_NAME = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_NOTE,
    .id = "NAME_ID",
    .name = "NAME",
    .state_size = sizeof(NAME_state),
    .state_align = _Alignof(NAME_state),
    .params = { [NAME_UPPER_PARAM_INTERVAL] = { "interval", 19114 } }, /* 7 semitones */
    .help = { "each note, and one above it" },
    .init = init,
    .handle_event = handle_event,
    .notes = notes,
    .show = show,
};
'''

NOTE_TEST = r'''/*
 * NAME's tests (docs/modules.md, "Testing"): run on this computer with `jimos module test DIR`. A note played comes
 * out with its second note, once; its note-off ends both; with no interval there is no second note. A note with an id
 * (an MPE controller's) keeps it; the second note has none.
 */
#include "jim/engines/NAME.h"
#include "support/test.h"

static uint64_t memory[64];

static void *fresh(void)
{
    CHECK(jim_engine_NAME.state_size <= sizeof memory);
    for (uint32_t i = 0; i < sizeof memory / sizeof memory[0]; i++) {
        memory[i] = 0;
    }
    const jim_module_config config = { .max_frames = 64u }; /* no log here: jim_log checks for null */
    jim_engine_NAME.init(memory, &config);
    return memory;
}

/* A key down or up, then the chunk's notes into `out`: how many. */
static uint32_t play(void *s, uint8_t type, uint8_t note, jim_event *out)
{
    const jim_event e = { 0, type, note, 100, 0, 0 };
    jim_engine_NAME.handle_event(s, &e);
    return jim_engine_NAME.notes(s, 64, out, JIM_NOTES_MAX);
}

static void a_note_and_its_second(void)
{
    jim_event out[JIM_NOTES_MAX];
    void *s = fresh();
    CHECK_EQ_I(play(s, JIM_EVENT_NOTE_ON, 60, out), 2);
    CHECK_EQ_I(out[0].note, 60);
    CHECK_EQ_I(out[1].note, 67); /* a fifth above, as it starts */
    CHECK_EQ_I(out[1].type, JIM_EVENT_NOTE_ON);
    CHECK_EQ_I(jim_engine_NAME.notes(s, 64, out, JIM_NOTES_MAX), 0); /* given once */
    CHECK_EQ_I(play(s, JIM_EVENT_NOTE_OFF, 60, out), 2);
    CHECK_EQ_I(out[1].note, 67);
    CHECK_EQ_I(out[1].type, JIM_EVENT_NOTE_OFF);
}

static void a_note_keeps_its_id(void)
{
    jim_event out[JIM_NOTES_MAX];
    void *s = fresh();
    const jim_event on = { 0, JIM_EVENT_NOTE_ON, 60, 100, 0, 5 }; /* id 5 (JIM_NOTE_ID) */
    jim_engine_NAME.handle_event(s, &on);
    CHECK_EQ_I(jim_engine_NAME.notes(s, 64, out, JIM_NOTES_MAX), 2);
    CHECK_EQ_I(JIM_NOTE_ID(&out[0]), 5);
    CHECK_EQ_I(JIM_NOTE_ID(&out[1]), 0);
}

static void no_interval_no_second(void)
{
    jim_event out[JIM_NOTES_MAX];
    void *s = fresh();
    const jim_event none = { 0, JIM_EVENT_PARAM, 0, 0, NAME_UPPER_PARAM_INTERVAL, 0 };
    jim_engine_NAME.handle_event(s, &none);
    CHECK_EQ_I(play(s, JIM_EVENT_NOTE_ON, 60, out), 1);
    CHECK_EQ_I(play(s, JIM_EVENT_NOTE_OFF, 60, out), 1);
}

int main(void)
{
    RUN(a_note_and_its_second);
    RUN(a_note_keeps_its_id);
    RUN(no_interval_no_second);
    return test_summary();
}
'''

MODULATOR = r'''/*
 * NAME: a JimOS modulator, from `jimos module new --kind modulator` (docs/modules.md, "Your first module"). Yours
 * to change.
 *
 * A modulator moves one parameter of another module (T4): once a chunk (every 32 frames) the core calls modulate(),
 * adds the offset it returns to the parameter the owner aimed it at, and sends the sum on as an ordinary parameter
 * event. White and orange are the core's (the target and its parameter), so a modulator names only blue and green.
 * This one is a triangle wave: rate (0.1 to 10 Hz) and depth. It makes no sound itself, so it has no process().
 * It says hello in JimOS's log (config->log, the capability "log" in module.json).
 */
#include "jim/engines/NAME.h"

typedef struct NAME_state {
    const jim_log_service *log; /* the core's table (not into this state): kept from init */
    uint32_t phase, increment;  /* 2^32 a cycle; a frame's step */
    q15 depth;
} NAME_state;

static void set(NAME_state *s, unsigned p, q15 v)
{
    v = v < 0 ? 0 : v;
    if (p == NAME_UPPER_PARAM_RATE) {
        const uint32_t tenths = 1u + (uint32_t)v * 99u / Q15_MAX; /* 0.1 to 10 Hz */
        s->increment = tenths * 9739u;                            /* 2^32 / 44100 / 10: a tenth of a hertz */
    } else if (p == NAME_UPPER_PARAM_DEPTH) {
        s->depth = v;
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    NAME_state *s = state;
    s->log = config->log;
    set(s, NAME_UPPER_PARAM_RATE, jim_engine_NAME.params[NAME_UPPER_PARAM_RATE].initial);
    set(s, NAME_UPPER_PARAM_DEPTH, jim_engine_NAME.params[NAME_UPPER_PARAM_DEPTH].initial);
    jim_log(s->log, JIM_LOG_INFO, "hello from NAME");
}

static void handle_event(void *state, const jim_event *event)
{
    if (event->type == JIM_EVENT_PARAM) {
        set(state, event->param, event->value);
    }
}

/* `frames` on: the offset now, -Q15_MAX to Q15_MAX, the depth applied. */
static q15 modulate(void *state, uint32_t frames)
{
    NAME_state *s = state;
    s->phase += s->increment * frames;
    const int32_t ramp = (int32_t)(s->phase >> 16) - 32768;         /* -32768 to 32767 over a cycle */
    const int32_t triangle = (ramp < 0 ? -ramp : ramp) * 2 - 32768; /* from the top down to the bottom and back */
    return (q15)(triangle * s->depth / 32768);
}

const jim_module jim_engine_NAME = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_MODULATOR,
    .listed = { NAME_UPPER_PARAM_RATE + 1u, NAME_UPPER_PARAM_DEPTH + 1u, 0 }, /* the modulators list's bars */
    .id = "NAME_ID",
    .name = "NAME",
    .state_size = sizeof(NAME_state),
    .state_align = _Alignof(NAME_state),
    .params = { [NAME_UPPER_PARAM_RATE] = { "rate", 8000 }, [NAME_UPPER_PARAM_DEPTH] = { "depth", 16384 } },
    .help = { "a triangle wave on white's parameter" },
    .init = init,
    .handle_event = handle_event,
    .modulate = modulate,
};
'''

MODULATOR_TEST = r'''/*
 * NAME's tests (docs/modules.md, "Testing"): run on this computer with `jimos module test DIR`. The offset swings
 * both ways within the depth, is nothing with no depth, and is the same however the time is cut into calls.
 */
#include "jim/engines/NAME.h"
#include "support/test.h"

static uint64_t memory[16];

static void *fresh(q15 depth)
{
    CHECK(jim_engine_NAME.state_size <= sizeof memory);
    for (uint32_t i = 0; i < sizeof memory / sizeof memory[0]; i++) {
        memory[i] = 0;
    }
    const jim_module_config config = { .max_frames = 64u }; /* no log here: jim_log checks for null */
    jim_engine_NAME.init(memory, &config);
    const jim_event fast = { 0, JIM_EVENT_PARAM, 0, 0, NAME_UPPER_PARAM_RATE, Q15_MAX };
    const jim_event deep = { 0, JIM_EVENT_PARAM, 0, 0, NAME_UPPER_PARAM_DEPTH, depth };
    jim_engine_NAME.handle_event(memory, &fast);
    jim_engine_NAME.handle_event(memory, &deep);
    return memory;
}

static void swings_within_its_depth(void)
{
    void *s = fresh(16384);
    int32_t low = 0, high = 0;
    for (int i = 0; i < 300; i++) { /* 9600 frames: two cycles at 10 Hz */
        const q15 v = jim_engine_NAME.modulate(s, 32);
        low = v < low ? v : low;
        high = v > high ? v : high;
    }
    CHECK(high > 15000 && high <= 16384);
    CHECK(low < -15000 && low >= -16384);
}

static void nothing_without_depth(void)
{
    void *s = fresh(0);
    for (int i = 0; i < 300; i++) {
        CHECK_EQ_I(jim_engine_NAME.modulate(s, 32), 0);
    }
}

static void the_same_however_it_is_called(void)
{
    void *s = fresh(Q15_MAX);
    (void)jim_engine_NAME.modulate(s, 64);
    const q15 whole = jim_engine_NAME.modulate(s, 64);
    s = fresh(Q15_MAX);
    q15 pieces = 0;
    for (int i = 0; i < 4; i++) {
        pieces = jim_engine_NAME.modulate(s, 32);
    }
    CHECK_EQ_I(pieces, whole);
}

int main(void)
{
    RUN(swings_within_its_depth);
    RUN(nothing_without_depth);
    RUN(the_same_however_it_is_called);
    return test_summary();
}
'''

CLOCK = r'''/*
 * NAME: a JimOS clock, from `jimos module new --kind clock` (docs/modules.md, "Your first module"). Yours to change.
 *
 * A clock is the tempo key's page and the click. The tempo itself is the core's (the transport service, the
 * capability "transport"): blue asks for a BPM more or less a detent, and the page shows what the state says,
 * whoever set it. While the transport plays, process() gives a short click on every beat, found from the clock's
 * ticks (96 a beat: jim/dsp/tick.h), at the same frame whatever the block size; the core adds it to the master.
 * It says hello in JimOS's log (config->log, the capability "log").
 */
#include "jim/engines/NAME.h"

#include "jim/dsp/tick.h"
#include "jim/gfx.h"

#define CLICK_FRAMES 220u /* 5 ms */

typedef struct NAME_state {
    const jim_log_service *log;             /* the core's tables (not into this state): kept from init */
    const jim_transport_service *transport;
    jim_tick_reader reader;
    uint32_t click_left; /* frames of the click still to come */
    q15 level;
} NAME_state;

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    NAME_state *s = state;
    s->log = config->log;
    s->transport = config->transport;
    s->level = jim_engine_NAME.params[NAME_UPPER_PARAM_LEVEL].initial;
    jim_log(s->log, JIM_LOG_INFO, "hello from NAME");
}

static void handle_event(void *state, const jim_event *event)
{
    NAME_state *s = state;
    if (event->type == JIM_EVENT_TURN && event->param == NAME_UPPER_PARAM_TEMPO && s->transport) {
        const int32_t now = s->transport->state->tempo_x100; /* ask from the state; the core keeps it in range */
        (void)jim_transport_tempo(s->transport, (uint32_t)(now + event->value * 100));
    } else if (event->type == JIM_EVENT_PARAM && event->param == NAME_UPPER_PARAM_LEVEL) {
        s->level = event->value < 0 ? 0 : event->value;
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    (void)in_left, (void)in_right;
    NAME_state *s = state;
    const jim_clock *clock = s->transport ? &s->transport->state->clock : 0;
    uint32_t ticks[4], at[4], next = 0;
    const uint32_t n = clock ? jim_tick_read(&s->reader, clock->tick, clock->tick_fraction,
                                             clock->frames_per_tick_q16, frames, ticks, at, 4) : 0u;
    const q31 loud = q15_to_q31(s->level) >> 2;
    for (uint32_t i = 0; i < frames; i++) {
        if (next < n && at[next] == i) { /* a tick starts on this frame: every 96th is a beat */
            s->click_left = clock->running && ticks[next] % JIM_PPQN == 0u ? CLICK_FRAMES : s->click_left;
            next++;
        }
        q31 v = 0;
        if (s->click_left) { /* a square wave, 16 frames up and 16 down: 1378 Hz */
            v = (s->click_left-- & 16u) ? loud : -loud;
        }
        out_left[i] = v;
        out_right[i] = v;
    }
}

/* The tempo in words ("120.0"), from the core's state; the level the host's way. */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const NAME_state *s = state;
    if (param != NAME_UPPER_PARAM_TEMPO || !s->transport || max < 8u) {
        return -2;
    }
    const int32_t tempo = s->transport->state->tempo_x100; /* one field: whole, even as the audio path publishes */
    char n[12];
    jim_decimal(n, tempo / 100);
    jim_str_copy(text, (int)max, n);
    jim_str_append(text, (int)max, ".");
    jim_decimal(n, tempo % 100 / 10);
    jim_str_append(text, (int)max, n);
    return (tempo - 4000) * 1000 / 26000; /* 40 to 300 BPM */
}

const jim_module jim_engine_NAME = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_CLOCK,
    .id = "NAME_ID",
    .name = "NAME",
    .state_size = sizeof(NAME_state),
    .state_align = _Alignof(NAME_state),
    .endless = 1u << NAME_UPPER_PARAM_TEMPO, /* the tempo is the core's: a turn asks, the host keeps no value */
    .params = { [NAME_UPPER_PARAM_TEMPO] = { "tempo", 0 }, [NAME_UPPER_PARAM_LEVEL] = { "click", 16384 } },
    .help = { "the tempo, and a click on each beat" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .show = show,
};
'''

CLOCK_TEST = r'''/*
 * NAME's tests (docs/modules.md, "Testing"): run on this computer with `jimos module test DIR`. The transport is the
 * test's own table (a state it sets, requests it notes): a turn asks for the tempo; the click sounds on a beat
 * while the transport plays, and not while it is stopped.
 */
#include "jim/engines/NAME.h"
#include "support/test.h"
#include "support/transport_quiet.h"

static uint64_t memory[16];
static jim_transport_status song;
static uint32_t asked; /* the tempo last asked for */

static int take_tempo(const jim_transport_service *t, uint32_t bpm_x100)
{
    (void)t;
    asked = bpm_x100;
    return 0;
}

static void *fresh(void)
{
    static jim_transport_service transport = JIM_TRANSPORT_QUIET(&song);
    transport.set_tempo = take_tempo;
    CHECK(jim_engine_NAME.state_size <= sizeof memory);
    for (uint32_t i = 0; i < sizeof memory / sizeof memory[0]; i++) {
        memory[i] = 0;
    }
    song = (jim_transport_status){ .tempo_x100 = 12000 };
    song.clock.frames_per_tick_q16 = 15052800u; /* 120 BPM: 229.6875 frames a tick */
    song.clock.beats_per_bar = 4;
    asked = 0;
    const jim_module_config config = { .max_frames = 64u, .transport = &transport };
    jim_engine_NAME.init(memory, &config);
    return memory;
}

static void a_turn_asks_for_the_tempo(void)
{
    void *s = fresh();
    const jim_event up = { 0, JIM_EVENT_TURN, 0, 0, NAME_UPPER_PARAM_TEMPO, 3 };
    jim_engine_NAME.handle_event(s, &up);
    CHECK_EQ_I(asked, 12300);
}

/* Two blocks, the second starting in tick `tick` (the first in the tick before it): the second's peak. */
static q31 peak_at(uint32_t tick, uint8_t running)
{
    static q31 left[64], right[64];
    void *s = fresh();
    song.clock.running = running;
    song.clock.tick = tick - 1u;
    jim_engine_NAME.process(s, 0, 0, left, right, 64);
    song.clock.tick = tick;
    jim_engine_NAME.process(s, 0, 0, left, right, 64);
    q31 peak = 0;
    for (uint32_t i = 0; i < 64; i++) {
        peak = left[i] > peak ? left[i] : peak;
    }
    return peak;
}

static void a_click_on_the_beat(void)
{
    CHECK(peak_at(96, 1) > Q31_MAX / 100); /* tick 96 starts the second beat */
    CHECK_EQ_I(peak_at(95, 1), 0);         /* not a beat */
    CHECK_EQ_I(peak_at(96, 0), 0);         /* stopped */
}

int main(void)
{
    RUN(a_turn_asks_for_the_tempo);
    RUN(a_click_on_the_beat);
    return test_summary();
}
'''

UTILITY = r'''/*
 * NAME: a JimOS utility, from `jimos module new --kind utility` (docs/modules.md, "Your first module"). Yours to
 * change.
 *
 * A utility is a page about the unit itself, in settings (shift + help) under "utilities". No audio: it has no
 * process(), and every callback runs in the main loop. Its state is fresh each time the page opens (zeroed, then
 * init). Its page is a page like any module's: a parameter it names has a value the host keeps and sends
 * (JIM_EVENT_PARAM); one it also marks endless, as here, gets the detents instead (JIM_EVENT_TURN). The core draws
 * its named parameters as the kit's blocks with the words show() gives (a draw() of its own would have the whole
 * screen). This one counts blue's detents, and says hello in JimOS's log each time it opens (config->log, the
 * capability "log" in module.json).
 */
#include "jim/engines/NAME.h"

#include "jim/gfx.h"

typedef struct NAME_state {
    const jim_log_service *log; /* the core's table (not into this state): kept from init */
    int32_t turns;              /* blue's detents since the page opened */
} NAME_state;

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    NAME_state *s = state;
    s->log = config->log;
    jim_log(s->log, JIM_LOG_INFO, "hello from NAME");
}

static JIM_COLD void handle_event(void *state, const jim_event *event)
{
    NAME_state *s = state;
    if (event->type == JIM_EVENT_TURN && event->param == NAME_UPPER_PARAM_TURNS) {
        s->turns += event->value;
    }
}

/* The count in words; no gauge. */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const NAME_state *s = state;
    if (param != NAME_UPPER_PARAM_TURNS || max < 12u) {
        return -2;
    }
    jim_decimal(text, s->turns);
    return -1;
}

const jim_module jim_engine_NAME = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_UTILITY,
    .id = "NAME_ID",
    .name = "NAME",
    .state_size = sizeof(NAME_state),
    .state_align = _Alignof(NAME_state),
    .params = { [NAME_UPPER_PARAM_TURNS] = { "turns", 0 } },
    .endless = 1u << NAME_UPPER_PARAM_TURNS, /* the detents, not a value */
    .help = { "counts blue's detents" },
    .init = init,
    .handle_event = handle_event,
    .show = show,
};
'''

UTILITY_TEST = r'''/*
 * NAME's tests (docs/modules.md, "Testing"): run on this computer with `jimos module test DIR`. A page with no
 * audio: its turns are counted, and shown in words.
 */
#include "jim/engines/NAME.h"
#include "support/test.h"

static uint64_t memory[8];

static void counts_its_turns(void)
{
    CHECK(jim_engine_NAME.state_size <= sizeof memory);
    const jim_module_config config = { .max_frames = 64u }; /* no log here: jim_log checks for null */
    jim_engine_NAME.init(memory, &config);
    const jim_event up = { 0, JIM_EVENT_TURN, 0, 0, NAME_UPPER_PARAM_TURNS, 5 };
    const jim_event down = { 0, JIM_EVENT_TURN, 0, 0, NAME_UPPER_PARAM_TURNS, -2 };
    jim_engine_NAME.handle_event(memory, &up);
    jim_engine_NAME.handle_event(memory, &down);
    char text[16];
    CHECK_EQ_I(jim_engine_NAME.show(memory, NAME_UPPER_PARAM_TURNS, text, sizeof text), -1);
    CHECK(text[0] == '3' && text[1] == 0);
    CHECK(jim_engine_NAME.process == 0); /* a utility has no audio */
}

int main(void)
{
    RUN(counts_its_turns);
    return test_summary();
}
'''

EXPRESSION = r'''/*
 * NAME: a JimOS expression for the STYLE_CHANNEL channel, from `jimos module new --kind STYLE_KIND`
 * (docs/modules.md, "The services", `expression`). Yours to change.
 *
 * The page on T2 in STYLE_CHANNEL mode. A channel's expression is the core's state, the same for every instrument put
 * on the channel and saved with the sound. This page shows four of its settings:
 * STYLE_SHOWS.
 * It asks for a change at each turn (the expression service, the capability "expression") and keeps no setting
 * itself, so it always shows what the state says and another expression can take its place. No audio: it has no
 * process().STYLE_MORE It says hello in JimOS's log (config->log, the capability "log").
 */
#include "jim/engines/NAME.h"

#include "jim/gfx.h"

#define FIRST STYLE_FIRST /* the encoders are the channel's settings FIRST to FIRST + 3 */
#define DETENT 328 /* a detent: 1 % of a setting's 0 to 32767 */

typedef struct NAME_state {
    const jim_log_service *log;          /* the core's tables (not into this state): kept from init */
    const jim_expression_service *style;
} NAME_state;

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    NAME_state *s = state;
    s->log = config->log;
    s->style = config->expression;
    jim_log(s->log, JIM_LOG_INFO, "hello from NAME");
}

static JIM_COLD void handle_event(void *state, const jim_event *event)
{
    NAME_state *s = state;
    if (event->type == JIM_EVENT_TURN && s->style && event->param < JIM_ENCODERS) {
        const int32_t now = s->style->state->setting[FIRST + event->param]; /* ask from the state, never a copy */
        (void)jim_expression_set(s->style, FIRST + event->param, now + event->value * DETENT); /* kept in range */
    }
}

/* A block's words: the setting as the state has it, 0 to 100, and its gauge at the same place. */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const NAME_state *s = state;
    if (!s->style || param >= JIM_ENCODERS || max < 12u) {
        return -2;
    }
    const int32_t value = s->style->state->setting[FIRST + param];
    jim_decimal(text, (value * 100 + Q15_MAX / 2) / Q15_MAX);
    return (int)(value * 1000 / Q15_MAX);
}

const jim_module jim_engine_NAME = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = STYLE_C_KIND,
    .id = "NAME_ID",
    .name = "NAME",
    .state_size = sizeof(NAME_state),
    .state_align = _Alignof(NAME_state),
    .endless = 0xFu, /* every value is the core's: a turn asks for a change, the host keeps none */
    .params = { STYLE_PARAMS },
    .help = { "STYLE_HELP" },
    .init = init,
    .handle_event = handle_event,
    .show = show,
};
'''

EXPRESSION_TEST = r'''/*
 * NAME's tests (docs/modules.md, "Testing"): run on this computer with `jimos module test DIR`, against an expression
 * as a host without the core keeps it (jim/expression_host.h). A turn asks for a change of the channel's setting;
 * the page shows what the state says, also when something else changed it.
 */
#include "jim/engines/NAME.h"
#include "jim/expression_host.h"
#include "support/test.h"

#define FIRST STYLE_FIRST /* the page's first setting */

static uint64_t memory[8];
static jim_expression_host style;

static void *fresh(void)
{
    CHECK(jim_engine_NAME.state_size <= sizeof memory);
    jim_expression_host_init_for(&style, jim_engine_NAME.kind);
    const jim_module_config config = { .max_frames = 64u, .expression = &style.service };
    jim_engine_NAME.init(memory, &config);
    return memory;
}

static void a_turn_asks_for_a_change(void)
{
    void *s = fresh();
    jim_expression_host_set(&style, FIRST + 1u, 16384);
    const jim_event up = { 0, JIM_EVENT_TURN, 0, 0, 1, 10 };
    jim_engine_NAME.handle_event(s, &up);
    CHECK_EQ_I(style.state.setting[FIRST + 1u], 16384 + 3280);
    const jim_event far = { 0, JIM_EVENT_TURN, 0, 0, 1, -200 };
    jim_engine_NAME.handle_event(s, &far);
    CHECK_EQ_I(style.state.setting[FIRST + 1u], 0); /* the core keeps a value in range */
}

static void it_shows_the_state(void)
{
    void *s = fresh();
    char text[16];
    jim_expression_host_set(&style, FIRST, Q15_MAX); /* as a sound loaded would: not this page's doing */
    CHECK_EQ_I(jim_engine_NAME.show(s, 0, text, sizeof text), 1000);
    CHECK(text[0] == '1' && text[1] == '0' && text[2] == '0' && text[3] == 0);
    CHECK(jim_engine_NAME.process == 0); /* an expression has no audio */
}

int main(void)
{
    RUN(a_turn_asks_for_a_change);
    RUN(it_shows_the_state);
    return test_summary();
}
'''

# ---- the scaffold of each type (docs/modules.md, "The manifest by type") ----
#
# Kinds that share a shape share a template: `changes` are the (old, new) pairs that make the template this kind's
# (its header's line, its descriptor's kind, the service it asks). `params`: its header's enum. Every scaffold declares
# the capability "log" and says hello through it.
SYNTH_FIRST = ' * NAME: a JimOS synth, from `jimos module new` (docs/modules.md, "Your first module"). Yours to change.\n'
EFFECT_FIRST = ' * NAME: a JimOS effect, from `jimos module new` (docs/modules.md, "Your first module"). Yours to change.\n'
INSTRUMENT_PARAMS = ("CUTOFF", "RESONANCE", "RELEASE", "LEVEL")
EFFECT_PARAMS = ("TONE", "MIX", "LEVEL", "BALANCE")
EFFECT_LISTED = """    .kind = JIM_MODULE_EFFECT,
    .listed = { 0, 0, NAME_UPPER_PARAM_MIX + 1u }, /* the effects list shows its mix, on white */
"""


def expression(kind: str, channel: str, first: int, shows: str, params: str, more: str) -> dict:
    changes = (("STYLE_CHANNEL", channel), ("STYLE_KIND", kind), ("STYLE_SHOWS", shows), ("STYLE_MORE", more),
               ("STYLE_FIRST", f"{first}u"), ("STYLE_C_KIND", "JIM_MODULE_" + kind.upper().replace("-", "_")),
               ("STYLE_PARAMS", params), ("STYLE_HELP", f"the {channel} channel's expression"))
    return dict(source=EXPRESSION, test=EXPRESSION_TEST, params=(), capabilities=("log", "expression"),
                about=f"A page for the {channel} channel's expression: four of its settings, shown and changed. A "
                      "starting point.",
                changes=changes, test_changes=(("STYLE_FIRST", f"{first}u"),))


SCAFFOLDS = {
    "synth": dict(source=SYNTH, test=SYNTH_TEST, params=INSTRUMENT_PARAMS, capabilities=("log",),
                  about="A saw through a lowpass filter with an envelope: a starting point."),
    "drum": dict(source=SYNTH, test=SYNTH_TEST, params=INSTRUMENT_PARAMS, capabilities=("log",),
                 about="A saw through a lowpass filter with an envelope, on the drum channel: a starting point.",
                 changes=((SYNTH_FIRST,
                           " * NAME: a JimOS drum, from `jimos module new --kind drum` (docs/modules.md, \"Your first "
                           "module\"). Yours to\n * change.\n *\n * A drum is the drum channel's instrument: the "
                           "keyboard's 24 keys are its notes 36 to 59. Here each key plays the\n * voice below at "
                           "its pitch; a drum kit would give each key its own sound.\n"),
                          ("    .kind = JIM_MODULE_SYNTH,", "    .kind = JIM_MODULE_DRUM,"))),
    "effect": dict(source=EFFECT, test=EFFECT_TEST, params=EFFECT_PARAMS, capabilities=("log",),
                   about="A tone control, a dry/wet mix and a level: a starting point."),
    "input": dict(source=EFFECT, test=EFFECT_TEST, params=EFFECT_PARAMS, capabilities=("log", "input"),
                  about="The line input through a tone control, a mix and a level: a starting point.",
                  changes=((EFFECT_FIRST,
                            " * NAME: a JimOS input, from `jimos module new --kind input` (docs/modules.md, \"Your "
                            "first module\"). Yours to\n * change.\n *\n * An input is the input channel's source "
                            "(the mic key; shift + mic chooses it). It asks the core for the platform's\n * input "
                            "it wants (the input service, the capability \"input\": here the line in), which then "
                            "arrives as its\n * process()'s input, and gives the channel what it makes of it.\n"),
                           (EFFECT_LISTED, "    .kind = JIM_MODULE_INPUT,\n"),
                           ("    q31 lowpass[2];             /* left, right */",
                            "    const jim_input_service *input;\n    q31 lowpass[2];             /* left, right */"),
                           ("    s->log = config->log;\n",
                            "    s->log = config->log;\n    s->input = config->input;\n"
                            "    (void)jim_input_route(s->input, JIM_ROUTE_LINE); /* asked at init, and when its "
                            "page is shown */\n"),
                           ("        s->values[event->param] = event->value < 0 ? 0 : event->value;\n    }\n",
                            "        s->values[event->param] = event->value < 0 ? 0 : event->value;\n"
                            "    } else if (event->type == JIM_EVENT_SHOWN && event->value) {\n"
                            "        (void)jim_input_route(s->input, JIM_ROUTE_LINE);\n    }\n"))),
    "master": dict(
        source=EFFECT, test=EFFECT_TEST, params=EFFECT_PARAMS, capabilities=("log",),
        about="A tone control, a dry/wet mix and a level on the master, before its effects: a starting point.",
        changes=((EFFECT_FIRST,
                  " * NAME: a JimOS master module, from `jimos module new --kind master` "
                  "(docs/modules.md, \"The\n * master\"). Yours to change.\n *\n * A master module is "
                  "mixer mode's T2. Its process() is on the master's sound, after the mixer and before\n * "
                  "the master's effects (without one it would be a page only).\n"),
                 (EFFECT_LISTED, "    .kind = JIM_MODULE_MASTER,\n"))),  # no `listed`: in no effects list
    "note": dict(source=NOTE, test=NOTE_TEST, params=("INTERVAL",), capabilities=("log",),
                 about="A note effect: every note played, and a second note above it. A starting point."),
    "modulator": dict(source=MODULATOR, test=MODULATOR_TEST, params=("RATE", "DEPTH"), capabilities=("log",),
                      about="A triangle wave that moves another module's parameter: a starting point."),
    "clock": dict(source=CLOCK, test=CLOCK_TEST, params=("TEMPO", "LEVEL"), capabilities=("log", "transport"),
                  about="The tempo's page and a click on each beat: a starting point."),
    "utility": dict(source=UTILITY, test=UTILITY_TEST, params=("TURNS",), capabilities=("log",),
                    about="A page in settings that counts an encoder's turns: a starting point."),
    "synth-expression": expression(
        "synth-expression", "synth", 4, "the play mode, glide, unison's detune and the bend range",
        '{ "play mode", 0 }, { "glide", 0 }, { "unison", 0 }, { "bend range", 0 }',
        " The channel's envelope is a curve a synth expression may supply too\n * (jim/dsp/curve.h; docs/modules.md, "
        "\"The envelope's curve\"): this one leaves the curve as it is.\n *"),
    "drum-expression": expression(
        "drum-expression", "drum", 0, "the dynamic envelope over each hit, as its attack, middle and release levels "
        "and the plateau's place", '{ "attack", 0 }, { "middle", 0 }, { "release", 0 }, { "region", 0 }', ""),
}
NO_SCAFFOLD = {
    "multitrack": "it is the tape itself (the tracks service, big memory, its keys and its own screen): start "
            "from JimOS's own, modules/tape",
    "mixer": "it mixes the multitrack's tracks through the tracks service, with its own screen: start from JimOS's "
             "own, modules/mixer",
    "recorder": "it keeps a recording longer than its memory through the album service: start from JimOS's own, "
                "modules/recorder",
}

VERBS = {"new": cmd_new, "build": cmd_build, "test": cmd_test, "push": cmd_push_any, "install": cmd_install,
         "remove": cmd_remove, "info": cmd_info, "sessions": cmd_sessions,
         **{verb: jimos(verb) for verb in ("ui", "screenshot", "sim", "watch", "log", "do", "record")}}


def main(args: list[str]) -> int:
    if not args or args[0] in ("-h", "--help", "help"):
        print(__doc__)
        if CONFIG:  # what a module built here runs on: the JimOS of this SDK (docs/modules.md, "The SDK")
            print(f"This SDK: JimOS {CONFIG.get('version', '?')} ({CONFIG.get('jimos', '?')}), ABI {CONFIG.get('abi')}")
        return 0 if args else 2
    if args[0] not in VERBS:
        return fail(f"unknown verb '{args[0]}'\n{__doc__}")
    if args[0] not in ("new", "sessions") and not CONFIG:  # sessions: given its simulator and file, by a JimOS tree
        return fail(f"{SDK} isn't an SDK (no sdk.json): `jimos sdk export DIR` makes one")
    return VERBS[args[0]](args[1:])


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
