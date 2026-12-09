#!/usr/bin/env python3
"""jimos module push|install|remove|list --target device|info X.jmod: module files (ADR 0018), as tools/jimos_module.py's
verbs it doesn't know. The module file's format is tools/mkjmod.py's.

usage:
  jimos module push MODULE [--target device|emu|sim] [--modules DIR]
        into RAM, now, for developing and previewing: the unit (or op1emu) loads it at its next main-loop pass,
        replacing a module of its id where it plays, at a block boundary; nothing persists (power-off forgets it, and
        unloading it brings back the modules folder's file of its id). On the unit: the file staged with request 4's
        chunks, then request 15 (SAFETY.md S5's developer commands); what the unit did is printed. --target sim: the module built as a host library and put in the folder a running `jimos sim` watches
        (DIR, default build/host/sim-modules), which loads it at once.
  jimos module install MODULE [--target device|emu]
        into the unit's modules folder (modules/<kind>/<id>.jmod) with the storage's own file commands: it loads now,
        and at every start. A file it replaces is kept in build/modules/backup/ first.
  jimos module remove ID [--target device|emu]
        its file out of the modules folder: the unit unloads it (another of its kind takes its place, or none).
  jimos module list --target device|emu    the module files in the unit's modules folder
  jimos module info X.jmod [--json]        what a module file holds (tools/mkjmod.py info)

MODULE: a .jmod, or a module's folder (modules/chef, or chef), built first: the Blackfin library, then tools/mkjmod.py.
Exit status: 0 done, 1 refused (by the unit, or a bad file), 2 bad usage or a build failure.
"""
from __future__ import annotations

import importlib.util
import shutil
import subprocess
import sys
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "build" / "modules"
CHUNK_REQUEST, MODULE_REQUEST, MODULE_VALUE = 4, 15, 0x7E57  # ramrun.h; os_main.c (ADR 0018)
CHUNK = 56  # as tools/jimos.py's run: op1emu's EP0 FIFO holds 64 with the setup packet
FOLDER = "modules"


def tool(name: str):
    spec = importlib.util.spec_from_file_location(name, ROOT / "tools" / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def fail(text: str, status: int = 2) -> int:
    print(f"jimos module: {text}", file=sys.stderr)
    return status


def say(text: str) -> None:
    print(f"jimos module: {text}", flush=True)


def option(args: list[str], name: str, default: str) -> str:
    if name in args:
        i = args.index(name)
        if i + 1 < len(args):
            return args[i + 1]
        sys.exit(f"jimos module: {name} needs a value")
    return default


def positional(args: list[str]) -> list[str]:
    values = {option(args, o, "") for o in ("--target", "--port", "--modules")}
    return [a for a in args if not a.startswith("--") and a not in values]


def folder_of(name: str) -> Path | None:
    for p in (Path(name), ROOT / "modules" / name):
        if (p / "module.json").exists():
            return p.resolve()
    return None


def built(name: str) -> Path:
    """MODULE as a .jmod: the file itself, or its folder's built now."""
    if name.endswith(".jmod"):
        path = Path(name)
        if not path.exists():
            sys.exit(f"jimos module: {name}: no such file")
        return path
    folder = folder_of(name)
    if not folder:
        sys.exit(f"jimos module: {name}: not a .jmod nor a module's folder (one with a module.json)")
    say(f"building {folder.name} for the unit...")
    done = subprocess.run(["cmake", "--build", "--preset", "bfin-sim", "--target", "jimos-os", f"jim_engine_{folder.name}"],
                          cwd=ROOT, capture_output=True, text=True)
    if done.returncode != 0:
        sys.stderr.write(done.stdout[-3000:] + done.stderr[-2000:])
        sys.exit(2)
    OUT.mkdir(parents=True, exist_ok=True)
    out = OUT / f"{folder.name}.jmod"
    if subprocess.run([sys.executable, "-I", str(ROOT / "tools" / "mkjmod.py"), "build", str(folder), "--out",
                       str(out)], cwd=ROOT).returncode != 0:
        sys.exit(2)
    return out


def info_of(path: Path) -> dict:
    mkjmod = tool("mkjmod")
    try:
        info = mkjmod.read_info(path)
    except mkjmod.Refused as e:
        sys.exit(f"jimos module: {path}: {e}")
    if not info["crc_ok"]:
        sys.exit(f"jimos module: {path}: damaged (its CRC doesn't match)")
    return info


def push_device(path: Path, args: list[str]) -> int:
    blob = path.read_bytes()
    info = info_of(path)
    jimos = tool("jimos")
    read, request_out = jimos.connect("module push", args)

    def send(request: int, value: int, index: int, data: bytes) -> bool:
        try:
            return not request_out(request, value, index, data)
        except OSError:
            return False

    before = read(MODULE_REQUEST, 0)
    if len(before) < 2:
        return fail("the image doesn't answer request 15: is it a jimos-os with module files (ADR 0018)?", 1)
    started = time.monotonic()
    for at in range(0, len(blob), CHUNK):
        if not send(CHUNK_REQUEST, at & 0xFFFF, at >> 16, blob[at:at + CHUNK]):
            return fail(f"refused at byte {at}", 1)
    if not send(MODULE_REQUEST, MODULE_VALUE, 0, len(blob).to_bytes(4, "little") +
                zlib.crc32(blob).to_bytes(4, "little")):
        return fail("refused: the unit's copy doesn't match (length or CRC), or a load is still waiting", 1)
    want = (before[1] + 1) & 0xFF
    deadline = time.monotonic() + 10
    while time.monotonic() < deadline:
        reply = read(MODULE_REQUEST, 0)
        if len(reply) >= 2 and reply[1] == want and reply[0] == 0:
            text = reply[2:].decode("utf-8", "replace")
            ok = not ("refused" in text or "can't" in text)
            say(f"{info['id']} {info['version']}: {len(blob)} bytes in {time.monotonic() - started:.1f} s; "
                f"the unit: {text}")
            return 0 if ok else 1
        time.sleep(0.05)
    return fail("sent, but the unit didn't say it loaded it within 10 s (`jimos log` shows why)", 1)


def push_sim(name: str, args: list[str]) -> int:
    folder = folder_of(name)
    if not folder:
        return fail(f"{name}: --target sim takes a module's folder (built as a host library), not a .jmod")
    done = subprocess.run(["cmake", "--build", "--preset", "host", "--target", f"jim_sim_{folder.name}"], cwd=ROOT,
                          capture_output=True, text=True)
    if done.returncode != 0:
        sys.stderr.write(done.stdout[-3000:] + done.stderr[-2000:])
        return 2
    lib = ROOT / "build" / "host" / "platform" / "sim" / "modules" / f"{folder.name}.so"
    watch = Path(option(args, "--modules", str(ROOT / "build" / "host" / "sim-modules")))
    watch.mkdir(parents=True, exist_ok=True)
    temp = watch / f".{folder.name}.so.part"
    shutil.copyfile(lib, temp)
    temp.replace(watch / f"{folder.name}.so")  # whole, at once: the simulator never reads half a library
    say(f"{folder.name}: in {watch}: a `jimos sim` watching it (its default) loads it at its next frame")
    return 0


def install(path: Path, args: list[str]) -> int:
    blob = path.read_bytes()
    info = info_of(path)
    target = f"{info['folder']}{info['id']}.jmod"
    store = tool("jimos").Store("module install", args)
    try:
        old = store.pull(target)
    except OSError:
        old = None
    if old is not None:
        keep = OUT / "backup" / time.strftime(f"{info['id']}-%Y%m%d-%H%M%S.jmod")
        keep.parent.mkdir(parents=True, exist_ok=True)
        keep.write_bytes(old)
        say(f"the unit's {target} kept in {keep.relative_to(ROOT)}")
    try:
        store.push(target, blob)
    except OSError as e:
        return fail(f"install: {e}", 1)
    say(f"{target}: {info['id']} {info['version']} installed: the unit loads it now, and at every start")
    return 0


def remove(module_id: str, args: list[str]) -> int:
    store = tool("jimos").Store("module remove", args)
    for kind, _, is_dir in store.list(FOLDER):
        if is_dir and any(name == f"{module_id}.jmod" for name, _, d in store.list(f"{FOLDER}/{kind}") if not d):
            path = f"{FOLDER}/{kind}/{module_id}.jmod"
            if store.command(path, tool("jimos").REMOVE):
                return fail(f"remove: {path}: refused", 1)
            say(f"{path} removed: the unit unloads it")
            return 0
    return fail(f"remove: no {module_id}.jmod in the unit's modules folder", 1)


def list_device(args: list[str]) -> int:
    store = tool("jimos").Store("module list", args)
    found = 0
    for kind, _, is_dir in store.list(FOLDER):
        if not is_dir:
            print(f"{FOLDER}/{kind}  (ignored: module files go in {FOLDER}/<kind>/)")
            continue
        for name, size, d in store.list(f"{FOLDER}/{kind}"):
            if not d and name.endswith(".jmod"):
                print(f"{FOLDER}/{kind}/{name}  {size}")
                found += 1
    print(f"{found} module files")
    return 0


def main(args: list[str]) -> int:
    if not args or args[0] in ("-h", "--help"):
        print(__doc__)
        return 0 if args else 2
    verb, rest = args[0], args[1:]
    names = positional(rest)
    target = option(rest, "--target", "device")
    if verb == "push" and len(names) == 1:
        return push_sim(names[0], rest) if target == "sim" else push_device(built(names[0]), rest)
    if verb == "install" and len(names) == 1 and target != "sim":
        return install(built(names[0]), rest)
    if verb == "remove" and len(names) == 1 and target != "sim":
        return remove(names[0], rest)
    if verb == "list" and target in ("device", "emu"):
        return list_device(rest)
    if verb == "info" and len(names) == 1:
        return tool("mkjmod").main(["mkjmod", "info", names[0]] + (["--json"] if "--json" in rest else []))
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
