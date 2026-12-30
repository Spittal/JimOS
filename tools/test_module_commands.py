#!/usr/bin/env python3
"""The module author's commands, run for real and end to end (E322; docs/modules.md).

`jimos module build` was broken for every module from E300 until 0cae356: mkjmod refused the "computed" field the build
itself adds to the manifest it hands over, and nothing ran the command. So this runs the commands themselves, through
`jimos` as an author types them, each tool reading what the one before it wrote:

  a module of the tree (modules/TREE): the commands that exist for a folder of modules/ alone, built by the tree's
  own build. They can't be pointed anywhere else, so this group needs one of the tree's modules; everything expected
  of it is read from its own folder (its id, name, kind, version, test files), so nothing here says what that module
  is, and a change to it changes what is expected with it. If its own tests fail, that is its failure and is said,
  and the commands that need them passing aren't judged on it
      jimos module list, list --json, info (by folder and by id, --json), test, check, build (the unit's .jmod, read
      back with info), push --target sim (the simulator's file, read back) and its removal
  modules scaffolded outside the tree (`jimos module new`, built with the default SDK, build/sdk): what an outside
  author has
      a synth: new, check, build, info (the folder, both files), test, push --target sim (a simulator plays it from
      its first command); new refuses a folder in use, a type with no scaffold and an unknown type; a manifest with a
      key no module has, or a capability that isn't one, is refused by build with the reason
      a utility: install --target sim --store (the simulator loads it from its store as the unit does from its own:
      in its list, its page opened), remove; a mounted volume is refused, and an option nobody has
  the SDK exported with `jimos sdk export DIR` into a temporary folder
      what it holds; DIR/bin/jimos module new, test, build, info and push with it alone (every type's scaffold built
      with a fresh export: `jimos sdk check`; each type played in the simulator: tests/test_module_scaffold.py)
  the tables agree: the scaffold has every type of tools/mkjmod.py's TYPES or says why not, and the scaffold's test and
  its ctest list name the same types

It needs the Blackfin toolchain (`jimos module build` makes the unit's file), so jimos check runs it in its
Blackfin part, in the default tier: what breaks these commands is a change to a tool, and a tool's change runs only
that tier. The three groups run side by side (only the first uses cmake).

It takes about 5 s, so with --if-changed it is skipped when everything it reads is the bytes that last passed (the
tools, modules/TREE, the headers and test support the SDK exports, the build files, the simulator and the Blackfin
image: the way tools/check_device.py skips a test whose program didn't change). jimos check runs it so, and whole
with --device.

usage: test_module_commands.py [-v] [--if-changed]     -v: every command and its output
Exit status: 0 all held, 1 something didn't (each is said).
"""
from __future__ import annotations

import hashlib
import importlib.util
import json
import os
import subprocess
import sys
import tempfile
import threading
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

# Not signed in to the registry: `jimos module new` gives com.example ids, whoever runs this
os.environ["JIMOS_CONFIG_HOME"] = tempfile.mkdtemp(prefix="jimos-config-")
os.environ.pop("JIMOS_REGISTRY_TOKEN", None)

ROOT = Path(__file__).resolve().parent.parent
JIMOS = [sys.executable, "-I", str(ROOT / "tools" / "jimos.py")]
SIM = ROOT / "build" / "host" / "platform" / "sim" / "jimos-sim"
STAMP = ROOT / "build" / "test_module_commands.passed"
VERBOSE = "-v" in sys.argv
failures: list[str] = []
lock = threading.Lock()


def tool(name: str, folder: str = "tools"):
    spec = importlib.util.spec_from_file_location(name, ROOT / folder / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def failed(text: str) -> None:
    with lock:
        failures.append(text)
        print(f"test_module_commands: FAILED: {text}", flush=True)


def run(cmd: list, cwd: Path, status: int = 0, has: str | None = None) -> str:
    """A command as an author runs it: its exit status must be `status` and its output hold `has`. The output."""
    done = subprocess.run([str(c) for c in cmd], cwd=cwd, capture_output=True, text=True)
    text = done.stdout + done.stderr
    shown = " ".join("jimos" if c == JIMOS[2] else str(c) for c in cmd if c not in JIMOS[:2])
    if VERBOSE:
        with lock:
            print(f"$ {shown}\n{text}", flush=True)
    if done.returncode != status:
        failed(f"`{shown}` exited {done.returncode}, not {status}:\n{text[-3000:]}")
    elif has is not None and has not in text:
        failed(f"`{shown}` didn't say '{has}':\n{text[-3000:]}")
    return done.stdout


def jimos(*args, cwd: Path = ROOT, status: int = 0, has: str | None = None) -> str:
    return run([*JIMOS, *args], cwd, status, has)


def parsed(text: str, what: str):
    try:
        return json.loads(text)
    except ValueError:
        failed(f"{what}: not JSON:\n{text[:500]}")
        return {}


def check(condition: bool, text: str) -> None:
    if not condition:
        failed(text)


def session(work: Path, name: str, options: list, lines: str) -> None:
    """A simulator session: every expectation holds."""
    script = work / f"{name}.jss"
    script.write_text(lines)
    done = subprocess.run([str(SIM), *map(str, options), "--script", str(script)], capture_output=True, text=True,
                          cwd=work)
    if done.returncode != 0:
        failed(f"the simulator's session {name} exited {done.returncode}:\n{(done.stdout + done.stderr)[-3000:]}")


TREE = "status"  # the tree's module the tree's commands are run on: any would do (it builds quickly; in no set)


def own_tests_fail(folder: str) -> bool:
    """Whether the module's own tests fail without the commands tested here: the whole host build, then ctest."""
    built = subprocess.run(["cmake", "--build", "--preset", "host"], cwd=ROOT, capture_output=True, text=True)
    done = subprocess.run(["ctest", "--test-dir", str(ROOT / "build" / "host"), "-L", f"^module:{folder}$"],
                          capture_output=True, text=True)
    return built.returncode == 0 and done.returncode != 0 and "Not Run" not in done.stdout


def of_the_tree(work: Path) -> None:
    folder = ROOT / "modules" / TREE
    manifest = json.loads((folder / "module.json").read_text())  # what is expected of it: what its folder says
    mid, kind, version = manifest["id"], manifest["kind"], manifest["version"]
    privileged = manifest.get("privileged") is True
    folders = tool("check_modules").module_dirs()
    listed = jimos("module", "list", has=f"{len(folders)} modules")
    check(mid in listed, f"jimos module list: no {mid}")
    rows = parsed(jimos("module", "list", "--json"), "jimos module list --json")
    check(len(rows) == len(folders) and len({r.get("id") for r in rows}) == len(folders) and
          all(r.get("kind") and r.get("version") for r in rows),
          f"jimos module list --json: not a whole row a folder ({len(rows)} rows, {len(folders)} folders)")
    jimos("module", "info", TREE, has="runs     PRIVILEGED" if privileged else "runs     isolated")
    info = parsed(jimos("module", "info", mid, "--json"), "jimos module info --json")
    # its tests: one for each test file of its folder, the moved-state check, its sessions if it has any; no other's
    own = {t.stem for t in (folder / "tests").glob("test_*.c")} | {f"moved_{TREE}"} | (
        {f"ui_module_{TREE}"} if any((folder / "tests" / "ui").glob("*.jss")) else set())
    tests = set(info.get("tests", []))
    check(info.get("manifest") == manifest and info.get("problems") == [] and own <= tests and
          all(TREE in t for t in tests) and info.get("computed", {}).get("state_size", 0) > 0,
          f"jimos module info {mid} --json: not its manifest, computed fields and tests ({sorted(own)}): {info}")
    jimos("module", "info", "no_such_module", status=2, has="no module folder or id")
    # a test program that isn't built yet is built: once it was left out, and ctest said "Not Run" (E323)
    for t in (folder / "tests").glob("test_*.c"):
        (ROOT / "build" / "host" / "tests" / t.stem).unlink(missing_ok=True)
    ran = subprocess.run([*JIMOS, "module", "test", f"modules/{TREE}"], cwd=ROOT, capture_output=True, text=True)
    if ran.returncode != 0 and own_tests_fail(TREE):
        print(f"module commands: modules/{TREE}'s own tests fail (its failure, not these commands'): test, check and "
              "build aren't judged on it", flush=True)
        healthy = False
    else:
        healthy = True
        check(ran.returncode == 0 and "100% tests passed" in ran.stdout + ran.stderr,
              f"`jimos module test modules/{TREE}` exited {ran.returncode}:\n{(ran.stdout + ran.stderr)[-3000:]}")
        jimos("module", "check", f"modules/{TREE}", has=f"modules/{TREE}: passed")

    # build: the checked manifest with the build's computed fields, then mkjmod's file from it, read back
    jmod = ROOT / "build" / "modules" / f"{mid}-{version}.jmod"
    if healthy:
        jmod.unlink(missing_ok=True)
        jimos("module", "build", f"modules/{TREE}", has=f"build/modules/{mid}-{version}.jmod")
        check(jmod.exists(), f"jimos module build modules/{TREE} wrote no .jmod")
        handed = parsed((jmod.parent / f"{mid}-{version}.manifest.json").read_text(), "the built manifest")
        check("computed" in handed, "jimos module build: the manifest it hands mkjmod has no computed fields")
    if healthy and jmod.exists():
        read = parsed(jimos("module", "info", jmod, "--json"), "jimos module info X.jmod --json")
        check((read.get("id"), read.get("kind"), read.get("version"), read.get("crc_ok"), read.get("privileged")) ==
              (mid, kind, version, True, privileged),
              f"jimos module info of the built file: not what its module.json says: {read}")
        jimos("module", "info", jmod, has="PRIVILEGED" if privileged else "isolated: it can't reach the hardware")

    # the simulator: the tree's build of it, pushed into a watched folder
    watch = work / "watch"
    jimos("module", "push", f"modules/{TREE}", "--target", "sim", "--modules", watch, has=mid)
    pushed = parsed(jimos("module", "info", watch / f"{mid}.jmod", "--json"), "info of the pushed file")
    check(pushed.get("id") == mid and "host" in str(pushed.get("machine")),
          f"jimos module push --target sim: not the simulator's file of modules/{TREE}: {pushed}")
    jimos("module", "remove", mid, "--target", "sim", "--modules", watch, has="removed")


def scaffolded(work: Path) -> None:
    hum = work / "hum"
    jimos("module", "new", "hum", cwd=work, has="a synth called hum")
    jimos("module", "new", "hum", cwd=work, status=2, has="exists and isn't empty")
    jimos("module", "new", "reel", "--kind", "multitrack", cwd=work, status=2, has="no scaffold for a multitrack")
    jimos("module", "new", "piano", "--kind", "piano", cwd=work, status=2, has="KIND: synth")
    jimos("module", "new", "Hum", cwd=work, status=2, has="lower case")
    jimos("module", "check", hum, has="test_hum.c: passed")
    jimos("module", "build", hum, has="runs isolated")
    unit, sim = hum / "build" / "com.example.hum-0.1.0.jmod", hum / "build" / "com.example.hum-0.1.0.sim.jmod"
    check(unit.exists() and sim.exists(), "jimos module build DIR (outside the tree): not both module files")
    jimos("module", "info", hum, has='"id": "com.example.hum"')
    jimos("module", "info", unit, has="capabilities   log")
    jimos("module", "info", sim, has="host (the simulator)")
    jimos("module", "test", hum, has="test_hum.c: passed")
    watch = work / "hum-watch"
    jimos("module", "push", hum, "--target", "sim", "--modules", watch, has="com.example.hum")
    # what the watched folder holds is there for a session's first command, as `jimos ui --do` gives it
    session(work, "pushed", ["--modules", watch],
            "instrument synth hum\nwait 100ms\nexpect log loaded com.example.hum (sim), isolated\n"
            "expect log com.example.hum: hello from hum\ndown c4\nwait 300ms\nexpect audio active\nup c4\n")
    # the manifest's checks reach an author through the same command, with the reason
    manifest = json.loads((hum / "module.json").read_text())
    (hum / "module.json").write_text(json.dumps({**manifest, "master-bus": True}))
    jimos("module", "build", hum, status=1, has="unknown field 'master-bus'")
    (hum / "module.json").write_text(json.dumps({**manifest, "capabilities": ["log", "telepathy"]}))
    jimos("module", "build", hum, status=1, has="capability 'telepathy' is unknown")
    (hum / "module.json").write_text(json.dumps(manifest, indent=2) + "\n")


def installed(work: Path) -> None:
    """A scaffolded utility installed into a kept store, where the simulator reads it as the unit reads its own."""
    dial, store = work / "dial", work / "store"
    jimos("module", "new", "dial", "--kind", "utility", cwd=work, has="a utility called dial")
    jimos("module", "install", dial, "--target", "sim", status=2, has="--store DIR")
    jimos("module", "install", dial, "--target", "sim", "--store", store, has="installed")
    session(work, "installed", ["--store", store, "--seed", "none"],
            "wait 100ms\nexpect log loaded com.example.dial (disk), isolated\n"
            "down shift\npress help\nup shift\nturn enc4 4\npress enc4\nexpect ui bar.crumbs == settings / utilities\n"
            "expect ui row.0 == dial\npress enc4\nexpect ui bar.crumbs == utilities / dial\n")
    jimos("module", "remove", "com.example.dial", "--target", "sim", "--store", store, has="removed")
    check(not (store / "modules" / "com.example.dial.jmod").exists(), "jimos module remove --target sim left the file")
    jimos("module", "remove", "com.example.dial", "--target", "sim", "--store", store, status=1,
          has="no com.example.dial")
    volume = Path("/Volumes") / "jimos-test-no-such-unit"  # never there: the refusal comes before anything is made
    jimos("module", "install", dial, "--target", "sim", "--store", volume, status=1, has="mounted volume")
    check(not volume.exists(), f"jimos module install made {volume}")
    jimos("module", "push", dial, "--target", "sim", "--grant", "storage", status=2, has="no option --grant")


def exported(work: Path, sdk: Path) -> None:
    """With the exported SDK alone: its own command, from a folder that isn't the tree."""
    for part in ("bin/jimos", "sdk.json", "README", "include/jim/module.h", "include/jim/dsp/fixed.h",
                 "include/jim/ui.h", "lib/exports.def", "lib/exports.list", "lib/stacks.json", "host/lib/libjim_dsp.a",
                 "test/support/test.h", "tools/mkjmod.py"):
        check((sdk / part).exists(), f"jimos sdk export: no {part}")
    command = sdk / "bin" / "jimos"
    fx = work / "fx"
    run([command, "module", "new", "fx", "--kind", "effect"], work, has="an effect called fx")
    run([command, "module", "test", "fx"], work, has="test_fx.c: passed")
    run([command, "module", "build", "fx"], work, has="the unit's:")
    run([command, "module", "info", fx / "build" / "com.example.fx-0.1.0.jmod"], work, has="kind           effect")
    run([command, "module", "push", "fx", "--modules", work / "fx-watch"], work, has="com.example.fx")
    check((work / "fx-watch" / "com.example.fx.jmod").exists(), "jimos module push: nothing in the watched folder")
    run([command, "module", "remove", "com.example.fx", "--modules", work / "fx-watch"], work, has="out of")
    check(not (work / "fx-watch" / "com.example.fx.jmod").exists(), "jimos module remove: the file is still there")
    run([command], work, status=2, has="jimos module new NAME")
    run([command, "whoami", "--registry", "http://example.com"], work, status=1, has="plain http only")


def tables() -> None:
    """One list of types, in four places."""
    types = set(tool("mkjmod").TYPES)
    sdk = tool("jimos_module_sdk")
    check(set(sdk.SCAFFOLDS) | set(sdk.NO_SCAFFOLD) == types and not set(sdk.SCAFFOLDS) & set(sdk.NO_SCAFFOLD),
          f"tools/jimos_module_sdk.py: SCAFFOLDS and NO_SCAFFOLD aren't tools/mkjmod.py's TYPES, each once: "
          f"{sorted(types ^ (set(sdk.SCAFFOLDS) | set(sdk.NO_SCAFFOLD)))}")
    played = set(tool("test_module_scaffold", "tests").KINDS)
    check(played == set(sdk.SCAFFOLDS), f"tests/test_module_scaffold.py's KINDS aren't the scaffold's types: "
                                        f"{sorted(played ^ set(sdk.SCAFFOLDS))}")
    cmake = (ROOT / "tests" / "CMakeLists.txt").read_text()
    listed = cmake.split("foreach(kind", 1)[1].split(")", 1)[0].split() if "foreach(kind" in cmake else []
    check(set(listed) == set(sdk.SCAFFOLDS), f"tests/CMakeLists.txt's test_module_scaffold types aren't the "
                                             f"scaffold's: {sorted(set(listed) ^ set(sdk.SCAFFOLDS))}")
    usage = sdk.__doc__ + tool("jimos_module").__doc__ + tool("jimos_sdk").README
    for kind in sdk.SCAFFOLDS:
        check(usage.count(kind) >= 3, f"a usage text (the SDK's jimos, the checkout's jimos module, the SDK's README) doesn't name "
                                      f"the type {kind}")


def read_by_it() -> str:
    """A hash of everything these commands read: the same bytes, the same result."""
    files = [ROOT / "CMakeLists.txt", ROOT / "CMakePresets.json", ROOT / "jimos", SIM,
             ROOT / "build" / "bfin-sim" / "platform" / "op1" / "jimos-os.elf",
             ROOT / "tests" / "CMakeLists.txt", ROOT / "tests" / "test_module_scaffold.py"]
    for folder, pattern in (("tools", "*"), (f"modules/{TREE}", "*"),
                            ("tests/support", "*"), ("cmake", "*"), ("core", "*.h"), ("core", "*.def"),
                            ("core", "CMakeLists.txt")):
        files += [f for f in (ROOT / folder).rglob(pattern) if f.is_file() and "__pycache__" not in f.parts]
    digest = hashlib.sha256()
    for f in sorted(set(files)):
        digest.update(str(f.relative_to(ROOT)).encode() + b"\0")
        digest.update(f.read_bytes() if f.exists() else b"(none)")
    return digest.hexdigest()


def main() -> int:
    if not (ROOT / ".cache" / "toolchain" / "bfin" / "bin" / "bfin-elf-gcc").exists():
        print("test_module_commands: no Blackfin toolchain (jimos bootstrap): skipped")
        return 0
    before = read_by_it()
    if "--if-changed" in sys.argv and STAMP.exists() and STAMP.read_text().strip() == before:
        print("module commands: nothing they read changed since they last held (tools/test_module_commands.py)")
        return 0
    STAMP.unlink(missing_ok=True)
    status = held()
    if status == 0 and read_by_it() == before:
        STAMP.parent.mkdir(parents=True, exist_ok=True)
        STAMP.write_text(before + "\n")
    return status


def held() -> int:
    tables()
    with tempfile.TemporaryDirectory(prefix="jimos-commands-") as tmp:
        work = Path(tmp).resolve()
        # first, alone: both build what they hold with cmake, and the default SDK must be whole before it is used
        check(Path(jimos("sdk", "path").strip().splitlines()[-1]) == ROOT / "build" / "sdk", "jimos sdk path")
        jimos("sdk", "export", work / "sdk", has="bin/jimos builds a module anywhere")
        jimos("sdk", "export", "--help", cwd=work, has="What DIR holds")  # it once exported into a folder "--help"
        jimos("sdk", "export", "--fast", cwd=work, status=2, has="no option --fast")
        check(sorted(p.name for p in work.iterdir()) == ["sdk"], "jimos sdk export with an option made a folder")
        groups = {"tree": lambda: of_the_tree(work), "scaffold": lambda: scaffolded(work),
                  "installed": lambda: installed(work), "sdk": lambda: exported(work, work / "sdk")}
        with ThreadPoolExecutor() as pool:
            for name, done in [(n, pool.submit(g)) for n, g in groups.items()]:
                try:
                    done.result()
                except Exception as e:  # noqa: BLE001 (a missing file after a failed command: said, the rest still run)
                    failed(f"{name}: {type(e).__name__}: {e}")
    print(f"module commands: {'%d FAILED' % len(failures) if failures else 'list, info, test, check, build, new, '
          'push, install and remove held, in the tree, outside it and with an exported SDK alone'}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
