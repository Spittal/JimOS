#!/usr/bin/env python3
"""jimos module: the rudimentary package manager (ADR 0016 section 5; docs/modules.md), as tools/jimos.py's verb.

usage:
  jimos module list [--json]               every module: id, version, kind, ABI, whether it is in the bundled set the
                                           firmware package seeds (ADR 0018; JIM_BUNDLED_MODULES in CMakeLists.txt),
                                           from modules/*/module.json and the compiled descriptors
  jimos module info DIR|ID [--json]        one module's manifest (module.json) and what the build knows (state,
                                           memory, controls), and its tests. DIR: modules/gears or gears;
                                           ID: org.jimos.gears
  jimos module test DIR [--device] [--update-goldens] [SESSION...]
                                           builds and runs exactly that module's tests on the host (ctest's label
                                           module:<dir>): its C tests, the moved-state check (ADR 0013) and its
                                           sessions (DIR/tests/ui/*.jss in the simulator, against the goldens in
                                           DIR/tests/ui/golden/; the module is installed among the test modules
                                           of the other kinds (tests/modules) when a session starts, the only one of
                                           its own kind; `boot seed none` first in a session: it alone); --device: the C tests in the Blackfin simulator too;
                                           --update-goldens: its sessions (all, or the SESSIONs named) run alone and
                                           their goldens written: look at each PNG
  jimos module check DIR [--device]        its module.json against the compiled descriptor, its layering, its tests
  jimos module build DIR                   its library for the host and the Blackfin, then check (its tests, the
                                           moved-state check among them: ADR 0013, tests/support/moved.c, as the SDK's
                                           build runs it for a module outside the tree), the stack's worst
                                           case, the computed manifest in build/modules/<id>-<version>.json and the
                                           module file (.jmod) when tools/mkjmod.py exists (M4.5)
  jimos module bench DIR|FILE.jmod [--out RUN.json]
                                           what it costs, as the unit runs it (E404): its module file loaded into the
                                           core in the Blackfin simulator (bench/module_bench.c), isolated, put where
                                           its kind goes and played, at its initial values, each setting at each end,
                                           all at 0 and all at the top: each call's cycles against isolation's budget,
                                           its share of the audio time, and its screen. --out: the figures as a run
                                           for `jimos perf diff`. Exit 1 if a case is over isolation's budget.
  jimos module new NAME [--kind KIND] [DIR]
                                           a working module to start from, in DIR (default ./NAME): the SDK's
                                           scaffold (tools/jimos_module_sdk.py; docs/modules.md, "Your first module").
                                           KIND: synth (the default), drum, effect, input, master, note,
                                           modulator, clock, utility, synth-expression, drum-expression

A folder outside this tree's modules/ (one with a module.json, anywhere) is built, tested, checked, benched and pushed
with the module SDK (tools/jimos_sdk.py, exported into build/sdk when missing or stale): build writes DIR/build/ID-VERSION.jmod
and .sim.jmod; test runs DIR/tests/test_*.c on this computer; check is the manifest, then build and test.

Other verbs (push, install, remove) belong to the loader's tool (tools/jimos_module_loader.py)
when it is there.
Exit status: 0 ok, 1 a check or test failed, 2 bad usage or a build failure.
"""
from __future__ import annotations

import importlib.util
import json
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HOST = ROOT / "build" / "host"
BFIN = ROOT / "build" / "bfin-sim"
INFO = HOST / "tools" / "module_info" / ("jimos-module-info.exe" if os.name == "nt" else "jimos-module-info")
TOOLCHAIN = ROOT / ".cache" / "toolchain" / "bfin" / "bin" / "bfin-elf-gcc"
OUT = ROOT / "build" / "modules"


def tool(name: str):
    """A sibling tool as a module (python -I does not put this directory on the path)."""
    spec = importlib.util.spec_from_file_location(name, ROOT / "tools" / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def fail(text: str) -> None:
    """Bad usage or a build failure: exit status 2."""
    print(f"jimos module: {text}", file=sys.stderr)
    sys.exit(2)


def say(text: str) -> None:
    print(f"jimos module: {text}", flush=True)


def run(cmd: list[str], quiet: bool = True) -> int:
    if quiet:
        done = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
        if done.returncode != 0:
            sys.stderr.write(done.stdout + done.stderr)
        return done.returncode
    return subprocess.run(cmd, cwd=ROOT).returncode


def configure(preset: str, build: Path) -> None:
    if not (build / "CMakeCache.txt").exists() and run(["cmake", "--preset", preset]) != 0:
        fail(f"cmake --preset {preset} failed")


def build_targets(preset: str, build: Path, targets: list[str]) -> None:
    configure(preset, build)
    if run(["cmake", "--build", "--preset", preset, "--target", *targets]) != 0:
        fail(f"build failed: cmake --build --preset {preset} --target {' '.join(targets)}")


def descriptors() -> dict[str, dict]:
    build_targets("host", HOST, ["jimos-module-info"])
    return tool("check_modules").descriptors(INFO)


def manifest(folder: Path) -> dict | None:
    path = folder / "module.json"
    try:
        return json.loads(path.read_text())
    except (OSError, json.JSONDecodeError):
        return None


def folders() -> list[Path]:
    return tool("check_modules").module_dirs()


def outside(name: str) -> Path | None:
    """A module's folder outside this tree's modules/ (the SDK's to build), or None."""
    p = Path(name)
    if (p / "module.json").exists() and p.resolve().parent != (ROOT / "modules").resolve():
        return p.resolve()
    return None


def sdk(args: list[str]) -> int:
    """The module SDK's command (build/sdk/bin/jimos), the SDK exported first if it's missing or stale."""
    path = tool("jimos_sdk").ensure()
    return subprocess.run([sys.executable, "-I", str(path / "tools" / "jimos_module_sdk.py"), *args],
                          env={**os.environ, "JIMOS_MODULE_FROM": "tree"}).returncode  # its "next:" in our words


def resolve(name: str) -> Path:
    """A module folder from a path (modules/gears), a folder name (gears) or an id (org.jimos.gears)."""
    for candidate in (Path(name), ROOT / name, ROOT / "modules" / name):
        if (candidate / "CMakeLists.txt").exists() and candidate.resolve().parent == (ROOT / "modules").resolve():
            return candidate.resolve()
    for folder in folders():
        m = manifest(folder)
        if m and m.get("id") == name:
            return folder
    fail(f"no module folder or id '{name}' (jimos module list shows them)")


def tests_of(build: Path, folder: Path) -> list[dict]:
    """The ctest tests labelled module:<dir> in a configured build: name and program."""
    listing = subprocess.run(["ctest", "--test-dir", str(build), "--show-only=json-v1", "-L",
                              f"^module:{folder.name}$"], capture_output=True, text=True)
    if listing.returncode != 0:
        fail(f"ctest --show-only failed in {build}:\n{listing.stderr}")
    found = []
    for t in json.loads(listing.stdout).get("tests", []):
        # a test whose program isn't built yet (a new module's, a fresh checkout's) has no command in ctest's listing:
        # its name is its target then (tests/CMakeLists.txt, jim_make_test). Without this it was never built, and
        # ctest said "Not Run" (E323)
        command = t.get("command") or [t["name"]]
        elves = [c for c in command if c.endswith(".elf")]  # Blackfin: the simulator, then the program
        found.append({"name": t["name"], "program": elves[0] if elves else command[0]})
    return found


def positional(args: list[str]) -> list[str]:
    values = {args[i + 1] for i, a in enumerate(args[:-1]) if a == "--target"}  # an option's value
    return [a for a in args if not a.startswith("-") and a not in values]


def one_folder(args: list[str], usage: str) -> Path:
    names = positional(args)
    if len(names) != 1:
        fail(f"usage: {usage}")
    return resolve(names[0])


# ---- list, info ----

def bundled_set() -> set[str]:
    """The folders the firmware package seeds (ADR 0018): JIM_BUNDLED_MODULES in the root CMakeLists.txt."""
    text = (ROOT / "CMakeLists.txt").read_text()
    match = re.search(r"set\(JIM_BUNDLED_MODULES([^)]*)\)", text)
    return set(match.group(1).split()) if match else set()


def rows() -> list[dict]:
    compiled = descriptors()
    seeded = bundled_set()
    out = []
    for folder in folders():
        m = manifest(folder) or {}
        d = compiled.get(folder.name, {})
        out.append({"dir": f"modules/{folder.name}", "id": m.get("id", d.get("id")), "version": m.get("version"),
                    "kind": m.get("kind", d.get("kind")), "abi": m.get("abi", d.get("abi")), "name": d.get("name"),
                    "bundled": folder.name in seeded, "declares": declares_of(m)})
    return sorted(out, key=list_order)


def list_order(row: dict) -> tuple:
    """Where a module comes in a list of modules, as the core orders them (ADR 0018; core/os/src/audio.c's `listed`):
    by kind, then by the name the lists show (letters without their case, a run of digits as the number it writes:
    "tone 2" before "tone 10"), a tie by the id as bytes. The first of a kind fills its place on a fresh load."""
    kinds = {name: number for number, name in tool("mkjmod").KINDS.items()}
    name = (row.get("name") or "").encode()
    key = []
    for part in re.findall(rb"\d+|\D", name):
        if part.isdigit():
            digits = part.lstrip(b"0")
            key.append((0, 0x30, len(digits), digits))  # among other bytes where a digit is; then by its value
        else:
            key.append((0, part.lower()[0], 0, b""))
    return (kinds.get(row.get("kind"), 99), key, (row.get("id") or "").encode())


def declares_of(m: dict) -> list[str]:
    """What a manifest declares that the owner should see (ADR 0019, ADR 0020 section 1): privileged, and the
    capabilities that keep or change something on the unit."""
    changing = tool("mkjmod").CHANGING
    return (["PRIVILEGED"] if m.get("privileged") is True else []) + [
        c for c in m.get("capabilities", []) if isinstance(c, str) and c in changing]


def cmd_list(args: list[str]) -> int:
    target = option(args, "--target", "sim")
    if target != "sim":
        return loader(["list"] + args) if has_loader() else usage_exit(
            "list --target device needs the module files' loader (tools/jimos_module_loader.py)")
    table = rows()
    if "--json" in args:
        print(json.dumps(table, indent=2))
        return 0
    width = max(len(r["id"] or "") for r in table)
    print(f"{'kind':16} {'name':12}  {'id':{width}}  {'version':8} abi  bundled  declares")
    for r in table:
        print(f"{r['kind'] or '?':16} {r['name'] or '?':12}  {r['id'] or '?':{width}}  {r['version'] or '?':8} "
              f"{r['abi']!s:4} {'yes' if r['bundled'] else 'no':7}  {' '.join(r['declares']) or '-'}")
    print(f"{len(table)} modules, in the order the unit's lists show them: a kind's by name, and the first of a kind "
          f"fills its place on a fresh start (ADR 0018). Each runs isolated unless it declares PRIVILEGED (it then "
          f"runs outside isolation); storage and screen-set keep or change something on the unit. What a manifest "
          f"declares is given.")
    return 0


def cmd_info(args: list[str]) -> int:
    names = positional(args)
    if len(names) == 1 and names[0].endswith(".jmod"):
        return loader(["info"] + args) if has_loader() else usage_exit(
            "reading a .jmod waits for the module files (M4.5, tools/jimos_module_loader.py)")
    folder = one_folder(args, "jimos module info DIR|ID [--json]")
    m = manifest(folder)
    d = descriptors().get(folder.name)
    configure("host", HOST)
    tests = [t["name"] for t in tests_of(HOST, folder)]
    problems = tool("check_modules").check(INFO, [folder])
    settings = tool("mkjmod").type_settings(m)  # its type's own keys, the defaults filled in (docs/modules.md)
    info = {"dir": f"modules/{folder.name}", "manifest": m, "settings": settings, "computed": computed(d),
            "tests": tests, "problems": problems}
    if "--json" in args:
        print(json.dumps(info, indent=2))
        return 0
    m = m or {}
    print(f"{m.get('name', folder.name)} ({m.get('id', '?')}) {m.get('version', '?')}: {m.get('description', '')}")
    print(f"  folder   modules/{folder.name}")
    print(f"  kind     {m.get('kind', '?')}, ABI {m.get('abi', '?')}, {m.get('license', '?')}, by "
          f"{', '.join(m.get('authors', []))}")
    print("  settings " + (", ".join(f"{k}: {json.dumps(v)}" + ("" if k in m else " (default)")
                                     for k, v in settings.items())
                           or f"none (the type {m.get('kind', '?')} has no settings of its own)"))
    c = info["computed"]
    if c:
        print(f"  state    {c['state_size']} bytes, aligned {c['state_align']}; version {c['state_version']}")
        bulk = f"{c['bulk_size']} bytes" if c["bulk_size"] else "none"
        if "bulk_min" in m:
            bulk += f" (at least {m['bulk_min']})"
        print(f"  bulk     {bulk}")
        print(f"  presets  {c['presets']}; draws its own screen: "
              f"{'yes' if c['draws'] else 'no'}")
        print(f"  controls {', '.join(p or '-' for p in c['params'])}")
        taps = [t for t in c["taps"] if t]
        if taps:
            print(f"  taps     {', '.join(taps)}")
    caps = [c for c in m.get("capabilities", []) if isinstance(c, str)]
    changing = [c for c in caps if c in tool("mkjmod").CHANGING]
    print(f"  services {', '.join(caps) or 'none'}"
          + (f" ({', '.join(changing)}: keeps or changes something on the unit)" if changing else ""))
    if m.get("privileged") is True:
        reason = m.get("privileged_reason")
        print("  runs     PRIVILEGED: runs outside isolation" + (f": {reason}" if isinstance(reason, str) else ""))
    else:
        print("  runs     isolated")
    if "--target" in args and has_loader() and "id" in m:  # the unit's file of this id
        print(f"  on unit  {tool('jimos_module_loader').unit_line(m['id'], args)}")
    print(f"  tests    {', '.join(tests) if tests else 'none of its own'}")
    if "cpu" not in m:
        print("  cpu      not measured yet (ADR 0016 section 4)")
    for p in problems:
        print(f"  PROBLEM  {p}")
    return 1 if problems else 0


def computed(d: dict | None) -> dict | None:
    """What the build knows better than an author (ADR 0016 section 1: never written by hand)."""
    if d is None:
        return None
    keys = ("state_size", "state_align", "bulk_size", "state_version", "presets", "tracks", "keys",
            "endless", "params", "taps", "draws", "process")
    return {k: d[k] for k in keys}


# ---- test, check, build ----

def test_on(preset: str, build: Path, folder: Path) -> int:
    configure(preset, build)
    found = tests_of(build, folder)
    if not found:
        say(f"modules/{folder.name} has no tests of its own on {preset} (docs/modules.md: tests/test_<name>.c)")
        return 0
    sessions = [t for t in found if t["name"].startswith("ui_module_")]  # run by a script: the simulator is built
    programs = sorted({Path(t["program"]).name.removesuffix(".elf") for t in found if t not in sessions})
    build_targets(preset, build, [f"jim_engine_{folder.name}", *programs, *(["jimos-sim"] if sessions else [])])
    say(f"{len(found)} tests of modules/{folder.name} on {preset}")
    jobs = str(os.cpu_count() or 4)
    return 0 if run(["ctest", "--test-dir", str(build), "-L", f"^module:{folder.name}$", "-j", jobs,
                     "--output-on-failure"], quiet=False) == 0 else 1


def has_toolchain() -> bool:
    return TOOLCHAIN.exists()


def sessions(folder: Path, update: bool, names: list[str]) -> int:
    """The folder's sessions alone, by the code the SDK's `jimos module test` runs them with (--update-goldens)."""
    build_targets("host", HOST, ["jimos-sim"])
    m = manifest(folder) or {}
    script = [sys.executable, "-I", str(ROOT / "tools" / "jimos_module_sdk.py"), "sessions", str(folder), "--sim",
              str(HOST / "platform" / "sim" / "jimos-sim"), "--jmod",
              str(HOST / "platform" / "sim" / "jmod" / f"{m.get('id')}.jmod"), *(["--update-goldens"] if update else []),
              *names]
    return subprocess.run(script, cwd=ROOT).returncode


def cmd_test(args: list[str]) -> int:
    names = positional(args)
    if not names:
        fail("usage: jimos module test DIR [--device] [--update-goldens] [SESSION...]")
    folder = resolve(names[0])
    if "--update-goldens" in args or names[1:]:
        return sessions(folder, "--update-goldens" in args, names[1:])
    status = test_on("host", HOST, folder)
    if "--device" in args:
        if not has_toolchain():
            return usage_exit("--device needs the Blackfin toolchain (jimos bootstrap)")
        status |= test_on("bfin-sim", BFIN, folder)
    return status


def check_folder(folder: Path, device: bool) -> int:
    say(f"modules/{folder.name}: module.json against the compiled descriptor (ADR 0016)")
    build_targets("host", HOST, ["jimos-module-info"])
    status = 0 if tool("check_modules").main(["check_modules", str(INFO), str(folder)]) == 0 else 1
    say(f"modules/{folder.name}: layering (docs/architecture.md)")
    status |= run([sys.executable, "-I", str(ROOT / "tools" / "check_layers.py"), str(folder)], quiet=False) != 0
    status |= cmd_test([str(folder)] + (["--device"] if device else []))
    return status


def cmd_check(args: list[str]) -> int:
    folder = one_folder(args, "jimos module check DIR [--device]")
    status = check_folder(folder, "--device" in args)
    say(f"modules/{folder.name}: {'passed' if status == 0 else 'FAILED'}")
    return status


def cmd_build(args: list[str]) -> int:
    folder = one_folder(args, "jimos module build DIR")
    library = f"jim_engine_{folder.name}"
    say(f"modules/{folder.name}: {library} for the host")
    build_targets("host", HOST, [library])
    status = check_folder(folder, device=False)
    if status:
        say(f"modules/{folder.name}: checks failed; nothing written")
        return 1
    if not has_toolchain():
        return usage_exit("the Blackfin build needs its toolchain (jimos bootstrap)")
    say(f"modules/{folder.name}: {library} for the Blackfin, and the image it is built into")
    build_targets("bfin-sim", BFIN, [library, "jimos-os-empty"])  # mkjmod measures the stack against it
    say("the stack's worst case with it (issue #34)")
    if run([sys.executable, "-I", str(ROOT / "tools" / "check_stack.py"), str(BFIN)], quiet=False) != 0:
        return 1
    say("hand-written assembly's rules (issue #118)")
    if run([sys.executable, "-I", str(ROOT / "tools" / "check_asm.py"), str(folder)], quiet=False) != 0:
        return 1
    m = manifest(folder)
    d = descriptors()[folder.name]
    OUT.mkdir(parents=True, exist_ok=True)
    stem = f"{m['id']}-{m['version']}"
    manifest_out = OUT / f"{stem}.manifest.json"
    descriptor_out = OUT / f"{stem}.descriptor.json"
    manifest_out.write_text(json.dumps({**m, "computed": computed(d)}, indent=2) + "\n")
    descriptor_out.write_text(json.dumps(d, indent=2) + "\n")
    say(f"{manifest_out.relative_to(ROOT)}: the checked manifest and the computed fields")
    # ---- THE .jmod HOOK (ADR 0016 section 2, M4.5) ----
    # The module file is written by tools/mkjmod.py, the loader lane's (its format, its header, the imports). Everything
    # above is this verb's: the library built for both targets, the manifest checked against the descriptor, the tests
    # and the stack. When mkjmod.py exists it is called with what was checked; until then the verb stops here.
    jmod = OUT / f"{stem}.jmod"
    mkjmod = ROOT / "tools" / "mkjmod.py"
    if not mkjmod.exists():
        say(f"the module file ({jmod.relative_to(ROOT)}) waits for tools/mkjmod.py (M4.5): checks passed")
        return 0
    if run([sys.executable, "-I", str(mkjmod), "build", str(folder), "--manifest", str(manifest_out),
            "--descriptor", str(descriptor_out), "--out", str(jmod)], quiet=False) != 0:
        say("tools/mkjmod.py failed")
        return 1
    say(f"{jmod.relative_to(ROOT)}")
    return 0


# ---- bench (E404) ----

BENCH_RUN = TOOLCHAIN.parent / "bfin-elf-run"
BENCH_HEADER = BFIN / "bench" / "module-bench" / "module_bench_file.h"
BENCH_LINE = re.compile(r"^module bench \| (.+?) \| (.*)$")


def bench_file(name: str) -> Path:
    """The module file to measure: FILE.jmod as it is; a folder of this tree's built here (mkjmod, against the image
    without modules, as the firmware's bundled set is); one outside it built by the SDK."""
    if name.endswith(".jmod") and Path(name).is_file():
        return Path(name).resolve()
    away = outside(name)
    if away:
        m = manifest(away) or {}
        if sdk(["build", str(away)]) != 0:
            fail(f"the SDK's build of {away} failed")
        return away / "build" / f"{m.get('id')}-{m.get('version')}.jmod"
    folder = resolve(name)
    m = manifest(folder) or {}
    say(f"modules/{folder.name}: its module file for the unit")
    build_targets("bfin-sim", BFIN, [f"jim_engine_{folder.name}", "jimos-os-empty"])
    out = BFIN / "bench" / "module-bench" / f"{m.get('id', folder.name)}.jmod"
    out.parent.mkdir(parents=True, exist_ok=True)
    if run([sys.executable, "-I", str(ROOT / "tools" / "mkjmod.py"), "build", str(folder), "--build", str(BFIN),
            "--image", str(BFIN / "platform" / "op1" / "jimos-os-empty.elf"), "--out", str(out)]) != 0:
        fail(f"tools/mkjmod.py refused modules/{folder.name}")
    return out


def cmd_bench(args: list[str]) -> int:
    names = positional([a for i, a in enumerate(args) if not (i and args[i - 1] == "--out")])
    if len(names) != 1:
        fail("usage: jimos module bench DIR|FILE.jmod [--out RUN.json]")
    if not has_toolchain():
        return usage_exit("bench needs the Blackfin toolchain (jimos bootstrap)")
    jmod = bench_file(names[0])
    if not jmod.is_file():
        fail(f"no module file at {jmod}")
    BENCH_HEADER.parent.mkdir(parents=True, exist_ok=True)
    if run([sys.executable, "-I", str(ROOT / "tools" / "mkjmod.py"), "cfile", str(jmod), str(BENCH_HEADER),
            "jim_bench_jmod"]) != 0:
        fail(f"tools/mkjmod.py cfile failed on {jmod}")
    build_targets("bfin-sim", BFIN, ["jimos-module-bench"])
    say(f"{jmod.name} in the Blackfin simulator (simulator cycles: an estimate; the unit's meters decide)")
    sim = subprocess.Popen([str(BENCH_RUN), str(BFIN / "bench" / "jimos-module-bench.elf")], cwd=ROOT,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    metrics: dict[str, dict] = {}
    over = near = 0
    title = jmod.stem
    for line in sim.stdout:
        print(line, end="", flush=True)
        if line.startswith("module bench: ") and "(" in line:
            title = line.split(": ", 1)[1].strip()
        m = BENCH_LINE.match(line.strip())
        if not m:
            continue
        for label, value in re.findall(r"([a-z][a-z /0-9]*?) (\d+)(?= \||$)", m[2]):
            v = float(value)
            metrics[f"{m[1]} | {label}"] = {"mean": v, "min": v, "max": v, "n": 1}
            if label == "budget/1000":
                over += v >= 1000
                near += 800 <= v < 1000
    status = sim.wait()
    if status != 0:
        say("the simulator run failed (its output is above)")
        return 2
    if not metrics:
        say("nothing measured (its output is above)")
        return 0
    # E398: module code on the unit runs 1.1 to 1.25 times the simulator's cycles; 800 per mille of the budget here
    # is the unit's 1000 at 1.25
    if over:
        say(f"{over} case(s) over isolation's budget: the unit stops this module there")
    elif near:
        say(f"{near} case(s) within 1.25x of isolation's budget: measure them on the unit (jimos perf capture)")
    else:
        say("every case well inside isolation's budget")
    out = option(args, "--out", "")
    if out:
        Path(out).write_text(json.dumps({"label": title, "source": "jimos module bench (simulator cycles)",
                                         "metrics": metrics}, indent=1, sort_keys=True) + "\n")
        say(f"{out}: the figures as a run (jimos perf diff A B)")
    return 1 if over else 0


# ---- the rest ----

def option(args: list[str], name: str, default: str) -> str:
    if name in args:
        i = args.index(name)
        if i + 1 < len(args):
            return args[i + 1]
        fail(f"{name} needs a value")
    return default


def usage_exit(text: str) -> int:
    print(f"jimos module: {text}", file=sys.stderr)
    return 2


def has_loader() -> bool:
    return (ROOT / "tools" / "jimos_module_loader.py").exists()


def loader(args: list[str]) -> int:
    return tool("jimos_module_loader").main(args)


VERBS = {"list": cmd_list, "info": cmd_info, "test": cmd_test, "check": cmd_check, "build": cmd_build,
         "bench": cmd_bench}


def main(args: list[str]) -> int:
    if not args or args[0] in ("-h", "--help", "help"):
        print(__doc__)
        if has_loader():  # push, install, remove: its own usage
            print(tool("jimos_module_loader").__doc__)
        return 0 if args else 2
    verb, rest = args[0], args[1:]
    if verb == "new":
        return sdk(args)
    away = [outside(n) for n in positional(rest)]
    if verb == "test" and away and away[0]:  # its sessions' names and --update-goldens go with it
        return sdk([verb, str(away[0]), *[a for a in rest if a != positional(rest)[0]]])
    if verb in ("build", "info") and len(away) == 1 and away[0]:
        return sdk([verb, str(away[0])])
    if verb == "check" and len(away) == 1 and away[0]:  # the manifest (in build), the build's checks, the tests
        return sdk(["build", str(away[0])]) or sdk(["test", str(away[0])])
    if verb in VERBS:
        return VERBS[verb](rest)
    if has_loader():  # push, install, remove: the loader lane's (M4.5)
        return loader(args)
    print(f"jimos module: unknown verb '{verb}'\n{__doc__}")
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
