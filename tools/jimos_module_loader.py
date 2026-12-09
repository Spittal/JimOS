#!/usr/bin/env python3
"""jimos module push|install|remove|grant|revoke|list --target device|info X.jmod: module files (ADR 0018) and their
privileges (ADR 0019), as tools/jimos_module.py's verbs it doesn't know. The module file's format is tools/mkjmod.py's.

usage:
  jimos module push MODULE [--privileged] [--target device|emu|sim] [--modules DIR]
        into RAM, now, for developing and previewing: the unit (or op1emu) loads it at its next main-loop pass,
        replacing a module of its id where it plays, at a block boundary; nothing persists (power-off forgets it, and
        unloading it brings back the modules folder's file of its id). On the unit: the file staged with request 4's
        chunks, then request 15 (SAFETY.md S5's developer commands); what the unit did is printed. --target sim: the
        module built as a host library, wrapped as a host module file (its capabilities with it, ADR 0020) and put in
        the folder a running `jimos sim` watches (DIR, default build/host/sim-modules), which loads it at once.
        MODULE may be a folder outside this tree: it is built with the module SDK (tools/jimos_sdk.py).
        --privileged (the unit): this pushed copy runs privileged, the owner's grant for it alone (request 15's value
        0x7E58, E237): nothing is written to the unit's grants, and power-off or the next push forgets it.
  jimos module install MODULE [--privileged] [--target device|emu]
        into the unit's modules folder (modules/<id>.jmod) with the storage's own file commands: it loads now,
        and at every start. A file it replaces is kept in build/modules/backup/ first. --privileged: granted too
        (as `grant`), before the file goes in, so it loads privileged at once.
  jimos module remove ID [--target device|emu]
        its file out of the modules folder: the unit unloads it (another of its kind takes its place, or none).
  jimos module grant ID [--target device|emu]
        privileges for the module file ID in the unit's modules folder: it runs as JimOS's own code does (directly,
        unisolated). The grant is that file's (its CRC-32): a new file of that id runs isolated until granted again.
        The unit loads it again, privileged, at once.
  jimos module revoke ID [--target device|emu]     its privileges taken back: the unit loads it again, isolated
  jimos module list --target device|emu    the module files in the unit's modules folder, privileged or isolated
  jimos module info X.jmod [--json] [--target device|emu]
        what a module file holds (tools/mkjmod.py info), whether it asks for privileges; with --target, whether the
        unit has granted them to this file

Privileges (ADR 0019, SAFETY.md S10): a module file runs isolated unless the owner grants it privileges. Its manifest
may ask ("privileged": true); only a grant makes it so: these verbs, or a yes on the unit when it first loads. The grants
are the unit's system/privileged: "<file CRC-32> <id>" a line.

MODULE: a .jmod, or a module's folder (modules/chef, or chef), built first: the Blackfin library, then tools/mkjmod.py.
Exit status: 0 done, 1 refused (by the unit, or a bad file), 2 bad usage or a build failure.
"""
from __future__ import annotations

import importlib.util
import json
import shutil
import subprocess
import sys
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "build" / "modules"
CHUNK_REQUEST, MODULE_REQUEST, MODULE_VALUE = 4, 15, 0x7E57  # ramrun.h; os_main.c (ADR 0018)
MODULE_VALUE_PRIVILEGED = 0x7E58  # the same, the pushed copy privileged (E237)
REPLY = 64  # a reply's bytes at most (tools/jimos.py's connect reads 64)
CHUNK = 56  # as tools/jimos.py's run: op1emu's EP0 FIFO holds 64 with the setup packet
FOLDER = "modules"
GRANTS = "system/privileged"  # core/os/src/privilege.h
GRANTS_HEAD = "# JimOS privileges (ADR 0019): <file CRC-32> <module id>, one a line\n"  # as privilege.c writes it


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


def sdk_built(folder: Path, sim: bool) -> Path:
    """A folder outside this tree's modules/, built with the module SDK (tools/jimos_sdk.py): its .jmod for the unit,
    or the simulator's (.sim.jmod)."""
    say(f"building {folder} with the module SDK...")
    if tool("jimos_module").sdk(["build", str(folder)] + (["--sim-only"] if sim else [])) != 0:
        sys.exit(2)
    m = json.loads((folder / "module.json").read_text())
    return folder / "build" / f"{m['id']}-{m['version']}{'.sim' if sim else ''}.jmod"


def outside(folder: Path) -> bool:
    return folder.parent != (ROOT / "modules").resolve()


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
    if outside(folder):
        return sdk_built(folder, sim=False)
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


def reply_text(read, first: bytes) -> str:
    """What the last load or unload did, whole (E266). A reply is 64 bytes at most: two of state, then 62 of the text
    from the character the request names. A full one means there may be more: asked on from there, until one comes
    short. (An image from before E266 never fills a reply, so it is never asked twice.)"""
    text, piece = first[2:], first
    while len(piece) == REPLY and len(text) < 1024:
        piece = read(MODULE_REQUEST, len(text))
        if len(piece) < 2:
            break
        text += piece[2:]
    return text.decode("utf-8", "replace")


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
    value = MODULE_VALUE_PRIVILEGED if "--privileged" in args else MODULE_VALUE
    if not send(MODULE_REQUEST, value, 0, len(blob).to_bytes(4, "little") +
                zlib.crc32(blob).to_bytes(4, "little")):
        return fail("refused: the unit's copy doesn't match (length or CRC), or a load is still waiting", 1)
    want = (before[1] + 1) & 0xFF
    deadline = time.monotonic() + 10
    while time.monotonic() < deadline:
        reply = read(MODULE_REQUEST, 0)
        if len(reply) >= 2 and reply[1] == want and reply[0] == 0:
            text = reply_text(read, reply)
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
    watch = Path(option(args, "--modules", str(ROOT / "build" / "host" / "sim-modules")))
    watch.mkdir(parents=True, exist_ok=True)
    if outside(folder):  # the module SDK's: a host module file, its capabilities in its header (ADR 0020)
        sim = sdk_built(folder, sim=True)
        m = json.loads((folder / "module.json").read_text())
        temp = watch / f".{m['id']}.jmod.part"
        shutil.copyfile(sim, temp)
        temp.replace(watch / f"{m['id']}.jmod")  # whole, at once: the simulator never reads half a file
        say(f"{m['id']}: in {watch}: a `jimos sim` watching it (its default) loads it at its next frame")
        return 0
    done = subprocess.run(["cmake", "--build", "--preset", "host", "--target", f"jim_sim_{folder.name}"], cwd=ROOT,
                          capture_output=True, text=True)
    if done.returncode != 0:
        sys.stderr.write(done.stdout[-3000:] + done.stderr[-2000:])
        return 2
    lib = ROOT / "build" / "host" / "platform" / "sim" / "modules" / f"{folder.name}.so"
    m = json.loads((folder / "module.json").read_text())
    # ADR 0020: as a host module file (mkjmod host), so its manifest's capabilities come with it
    temp = watch / f".{m['id']}.jmod.part"
    done = subprocess.run([sys.executable, "-I", str(ROOT / "tools" / "mkjmod.py"), "host", str(lib), "--manifest",
                           str(folder / "module.json"), "--out", str(temp)], capture_output=True, text=True)
    if done.returncode != 0:
        sys.stderr.write(done.stdout + done.stderr)
        return 2
    temp.replace(watch / f"{m['id']}.jmod")  # whole, at once: the simulator never reads half a file
    say(f"{folder.name}: in {watch}: a `jimos sim` watching it (its default) loads it at its next frame")
    return 0


def grants_of(store) -> dict[str, str]:
    """The unit's grants: id -> the file's CRC-32 (8 hex digits), as privilege.c reads them."""
    try:
        text = store.pull(GRANTS).decode("utf-8", "replace")
    except OSError:
        return {}
    found = {}
    for line in text.splitlines():
        words = line.split("#", 1)[0].split()
        if len(words) >= 2 and len(words[0]) == 8 and all(c in "0123456789abcdefABCDEF" for c in words[0]):
            found[words[1]] = words[0].lower()
    return found


def write_grants(store, grants: dict[str, str]) -> None:
    store.push(GRANTS, (GRANTS_HEAD + "".join(f"{crc} {i}\n" for i, crc in grants.items())).encode())


def granted_say(module_id: str, crc: str) -> str:
    return f"{module_id} granted privileges (its file {crc}): the unit loads it again, unisolated"


def header_of(blob: bytes) -> dict | None:
    """A module file's id, CRC and request from its bytes (as mkjmod.read_info), or None if it isn't one."""
    import tempfile
    with tempfile.TemporaryDirectory() as d:
        p = Path(d) / "m.jmod"
        p.write_bytes(blob)
        try:
            return tool("mkjmod").read_info(p)
        except Exception:  # noqa: BLE001 (any file in the folder: not a module file is said, not raised)
            return None


def files_on(store) -> list[tuple[str, int]]:
    """The .jmod files in the unit's modules folder: (path, size)."""
    return [(f"{FOLDER}/{name}", size) for name, size, d in store.list(FOLDER) if not d and name.endswith(".jmod")]


def grant(module_id: str, args: list[str]) -> int:
    store = tool("jimos").Store("module grant", args)
    path = next((p for p, _ in files_on(store) if p.endswith(f"/{module_id}.jmod")), None)
    if not path:
        return fail(f"grant: no {module_id}.jmod in the unit's modules folder (install it with --privileged)", 1)
    info = header_of(store.pull(path))
    if not info or info["id"] != module_id or not info["crc_ok"]:
        return fail(f"grant: {path} isn't a whole module file of id {module_id}", 1)
    grants = grants_of(store)
    grants[module_id] = info["crc"]
    try:
        write_grants(store, grants)
    except OSError as e:
        return fail(f"grant: {e}", 1)
    say(granted_say(module_id, info["crc"]))
    return 0


def revoke(module_id: str, args: list[str]) -> int:
    store = tool("jimos").Store("module revoke", args)
    grants = grants_of(store)
    if module_id not in grants:
        return fail(f"revoke: {module_id} has no privileges on the unit", 1)
    del grants[module_id]
    try:
        write_grants(store, grants)
    except OSError as e:
        return fail(f"revoke: {e}", 1)
    say(f"{module_id}: privileges revoked: the unit loads it again, isolated")
    return 0


def install(path: Path, args: list[str]) -> int:
    blob = path.read_bytes()
    info = info_of(path)
    target = f"{info['folder']}{info['id']}.jmod"
    store = tool("jimos").Store("module install", args)
    if "--privileged" in args:  # granted first: the file then loads privileged at once, never isolated first
        grants = grants_of(store)
        grants[info["id"]] = info["crc"]
        try:
            write_grants(store, grants)
        except OSError as e:
            return fail(f"install: the grant: {e}", 1)
        say(granted_say(info["id"], info["crc"]).split(":")[0])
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
    how = "privileged" if "--privileged" in args else "isolated" + (
        " (it asks for privileges: the unit asks you)" if info["privileged_asked"] else "")
    say(f"{target}: {info['id']} {info['version']} installed, {how}: the unit loads it now, and at every start")
    return 0


def remove(module_id: str, args: list[str]) -> int:
    store = tool("jimos").Store("module remove", args)
    if any(name == f"{module_id}.jmod" for name, _, d in store.list(FOLDER) if not d):
        path = f"{FOLDER}/{module_id}.jmod"
        if store.command(path, tool("jimos").REMOVE):
            return fail(f"remove: {path}: refused", 1)
        say(f"{path} removed: the unit unloads it")
        grants = grants_of(store)
        if module_id in grants:  # its grant goes with it: installed again, it asks again
            del grants[module_id]
            write_grants(store, grants)
            say(f"{module_id}: its privileges revoked too")
        return 0
    return fail(f"remove: no {module_id}.jmod in the unit's modules folder", 1)


def list_device(args: list[str]) -> int:
    store = tool("jimos").Store("module list", args)
    for name, _, is_dir in store.list(FOLDER):
        if is_dir or not name.endswith(".jmod"):
            print(f"{FOLDER}/{name}  (ignored: the unit loads only .jmod files in {FOLDER}/ itself)")
    grants = grants_of(store)
    files = files_on(store)
    for path, size in files:
        info = header_of(store.pull(path))
        if not info:
            print(f"{path}  {size}  (not a module file)")
            continue
        if grants.get(info["id"]) == info["crc"]:
            how = "privileged"
        else:
            how = "isolated" + (" (asks for privileges)" if info["privileged_asked"] else "") + (
                " (granted another file of this id)" if info["id"] in grants else "")
        print(f"{path}  {size}  {info['version']}  {info['crc']}  {how}")
    for module_id in sorted(set(grants) - {Path(p).stem for p, _ in files}):
        print(f"(a grant for {module_id}, {grants[module_id]}: no file of that id)")
    print(f"{len(files)} module files")
    return 0


def info(name: str, args: list[str]) -> int:
    status = tool("mkjmod").main(["mkjmod", "info", name] + (["--json"] if "--json" in args else []))
    if "--json" in args:
        return status
    about = info_of(Path(name))  # its request: mkjmod's privileged_asked line
    if "--target" in args:
        grants = grants_of(tool("jimos").Store("module info", args))
        crc = grants.get(about["id"])
        print(f"{'on the unit':14} " + ("granted to this file: privileged" if crc == about["crc"] else
                                       f"granted to another file ({crc}): this one runs isolated" if crc else
                                       "not granted: isolated"))
    return status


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
    if verb in ("grant", "revoke") and len(names) == 1 and target != "sim":
        return (grant if verb == "grant" else revoke)(names[0], rest)
    if verb == "list" and target in ("device", "emu"):
        return list_device(rest)
    if verb == "info" and len(names) == 1:
        return info(names[0], rest)
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
