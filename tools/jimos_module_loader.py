#!/usr/bin/env python3
"""jimos module push|install|remove|list --target device|info X.jmod: module files (ADR 0018), as
tools/jimos_module.py's verbs it doesn't know. The module file's format is tools/mkjmod.py's.

usage:
  jimos module push MODULE [--target device|sim] [--modules DIR]
        into RAM, now, for developing and previewing: the unit loads it at its next main-loop pass,
        replacing a module of its id where it plays, at a block boundary; nothing persists (power-off forgets it, and
        unloading it brings back the modules folder's file of its id). On the unit: the file staged with request 4's
        chunks, then request 15 (SAFETY.md S5's developer commands); what the unit did is printed. --target sim: the
        module built as a host library, wrapped as a host module file (its capabilities with it, ADR 0020) and put in
        the folder a running `jimos sim` watches (DIR, default build/host/sim-modules), which loads it at once; it
        stays there for the next `jimos sim`, ui, screenshot and record until `remove ID --target sim`.
        MODULE may be a folder outside this tree: it is built with the module SDK (tools/jimos_sdk.py).
  jimos module install MODULE [--target device] [--yes]
        into the unit's modules folder (modules/<id>.jmod) with the storage's own file commands: it loads now,
        and at every start. A file it replaces is kept in build/modules/backup/ first. What its manifest declares
        is printed first: whether it is privileged, and the capabilities that keep or change something on the unit;
        replacing a file, what it declares beyond that file's. A privileged module asks for a yes before anything is
        written (issue #99); --yes (-y) answers it, for scripts and an author installing their own again. With no
        terminal to ask in and no --yes, a privileged module is refused. push never asks.
  jimos module install MODULE --target sim --store DIR [--yes]
        into the modules folder of a simulator's kept store (DIR/modules/<id>.jmod: `jimos sim --store DIR`), where the
        simulator reads it as the unit reads its own: at every start, and by the seed's rules.
  jimos module remove ID [--target device]
        its file out of the modules folder: the unit unloads it (another of its kind takes its place, or none).
  jimos module remove ID --target sim [--store DIR | --modules DIR]
        its file out of a kept store's modules folder, or (no --store) out of the folder a simulator watches
  jimos module list --target device    the module files in the unit's modules folder: privileged or isolated, and
                                           what each declares that keeps or changes something on the unit
  jimos module info X.jmod [--json]
        what a module file holds (tools/mkjmod.py info): its capabilities, whether it is privileged

What a module file is given is what its manifest declares (ADR 0019 and ADR 0020 section 1 as amended 2026-12-09,
SAFETY.md S10; E276). It runs isolated unless its manifest says "privileged": true; then it runs outside isolation, as
JimOS's own code does, with nothing fencing it. Every capability in its "capabilities" is given; `storage` (files in
its own folder, data/<id>/) and `screen-set` (the safe area) keep or change something on the unit, within the core's
limits. Nobody grants anything and the unit asks nothing: read what a module declares before you install it. These
verbs print it.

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
REPLY = 64  # a reply's bytes at most (tools/jimos.py's connect reads 64)
CHUNK = 56  # as tools/jimos.py's run
FOLDER = "modules"



def usage_exit(text: str) -> None:
    """Bad usage: said, and exit status 2 (issue #108: a failure on the way is 1)."""
    print(text, file=sys.stderr)
    sys.exit(2)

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
        usage_exit(f"jimos module: {name} needs a value")
    return default


def positional(args: list[str]) -> list[str]:
    values = {option(args, o, "") for o in ("--target", "--modules", "--store")}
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
            usage_exit(f"jimos module: {name}: no such file")
        return path
    folder = folder_of(name)
    if not folder:
        usage_exit(f"jimos module: {name}: not a .jmod nor a module's folder (one with a module.json)")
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
    show_declares(info, reason_of(args))
    if not send(MODULE_REQUEST, MODULE_VALUE, 0, len(blob).to_bytes(4, "little") +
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


def built_sim(name: str) -> tuple[Path, str]:
    """MODULE as the simulator's module file (a host library in a .jmod header, its manifest's capabilities with it:
    ADR 0020), built now, and its id."""
    folder = folder_of(name)
    if not folder:
        usage_exit(f"jimos module: {name}: --target sim takes a module's folder (built as a host library), not a .jmod")
    m = json.loads((folder / "module.json").read_text())
    if outside(folder):  # the module SDK's
        return sdk_built(folder, sim=True), m["id"]
    done = subprocess.run(["cmake", "--build", "--preset", "host", "--target", f"jim_sim_{folder.name}"], cwd=ROOT,
                          capture_output=True, text=True)
    if done.returncode != 0:
        sys.stderr.write(done.stdout[-3000:] + done.stderr[-2000:])
        sys.exit(2)
    lib = ROOT / "build" / "host" / "platform" / "sim" / "modules" / f"{folder.name}.so"
    OUT.mkdir(parents=True, exist_ok=True)
    out = OUT / f"{m['id']}.sim.jmod"
    done = subprocess.run([sys.executable, "-I", str(ROOT / "tools" / "mkjmod.py"), "host", str(lib), "--manifest",
                           str(folder / "module.json"), "--out", str(out)], capture_output=True, text=True)
    if done.returncode != 0:
        sys.stderr.write(done.stdout + done.stderr)
        sys.exit(2)
    return out, m["id"]


def not_a_volume(folder: Path) -> Path:
    """A simulator's folder is on this computer, never on a mounted volume: a unit in disk mode is one, and no tool
    writes there (SAFETY.md S5; AGENTS.md). Refused before anything is made or removed. (A checkout that itself lives
    on a volume keeps its own folders.)"""
    resolved = folder.resolve()
    if Path("/Volumes") in (resolved, *resolved.parents) and ROOT not in (resolved, *resolved.parents):
        sys.exit(f"jimos module: {folder} is on a mounted volume: the simulator's folders are this computer's (a "
                 "unit's disk is written only by its owner: SAFETY.md S5)")
    return folder


def placed(file: Path, folder: Path, module_id: str) -> Path:
    """`file` as folder/<id>.jmod, whole, at once: the simulator never reads half a file."""
    not_a_volume(folder)
    folder.mkdir(parents=True, exist_ok=True)
    temp = folder / f".{module_id}.jmod.part"
    shutil.copyfile(file, temp)
    temp.replace(folder / f"{module_id}.jmod")
    return folder / f"{module_id}.jmod"


def watch_of(args: list[str]) -> Path:
    return Path(option(args, "--modules", str(ROOT / "build" / "host" / "sim-modules")))


def push_sim(name: str, args: list[str]) -> int:
    sim, module_id = built_sim(name)
    watch = watch_of(args)
    placed(sim, watch, module_id)
    say(f"{module_id}: in {watch}: a `jimos sim` watching it (its default) loads it at its next frame, and so do "
        f"jimos ui, screenshot and record; `jimos module remove {module_id} --target sim` takes it out")
    return 0


def install_sim(name: str, args: list[str]) -> int:
    """Into a kept simulator store's modules folder: there it is read as the unit reads its own (ADR 0018)."""
    store = option(args, "--store", "")
    if not store:
        return fail("install --target sim needs --store DIR, the folder a `jimos sim --store DIR` keeps its storage "
                    "in (without --store each session starts with an empty one). To try a module in the simulator: "
                    "jimos module push MODULE --target sim")
    sim, module_id = built_sim(name)
    info = info_of(sim)
    there = Path(store) / FOLDER / f"{module_id}.jmod"
    show_declares(info, reason_of(args), header_of(there.read_bytes()) if there.exists() else None)
    no = agreed(info, args)
    if no is not None:
        return no
    target = placed(sim, Path(store) / FOLDER, module_id)
    sources = not_a_volume(Path(store) / "system") / "sources"
    sources.parent.mkdir(parents=True, exist_ok=True)
    blob = sim.read_bytes()
    sources.write_bytes(sources_with(sources.read_bytes() if sources.exists() else None, module_id,
                                     source_line(blob, info, "this computer")))
    say(f"{target}: {module_id} {info['version']} installed: `jimos sim --store {store}` loads it at every start (one "
        "running loads it within a second or two)")
    return 0


def remove_sim(module_id: str, args: list[str]) -> int:
    """Out of a kept simulator store's modules folder (--store DIR), or out of the folder a simulator watches."""
    store = option(args, "--store", "")
    folder = not_a_volume(Path(store) / FOLDER if store else watch_of(args))
    path = folder / f"{module_id}.jmod"
    if not path.exists():
        return fail(f"remove: no {module_id}.jmod in {folder}", 1)
    path.unlink()
    say(f"{path} removed" + (": a simulator on that store unloads it" if store else
                             ": gone at the simulator's next start (in one that is running: module unload "
                             f"{module_id})"))
    return 0


OPTIONS = {"--target", "--modules", "--store", "--json", "--build", "--preset", "--sim-only", "--manifest", "--out",
           "--yes"}


def reason_of(args: list[str]) -> str | None:
    """The manifest's optional "privileged_reason" when MODULE was named as a folder (a .jmod doesn't carry it)."""
    for name in positional(args):
        folder = folder_of(name)
        if folder:
            try:
                reason = json.loads((folder / "module.json").read_text()).get("privileged_reason")
            except (OSError, ValueError):
                return None
            return reason if isinstance(reason, str) else None
    return None


def declares_lines(info: dict, reason: str | None = None) -> list[str]:
    """What the file's manifest declares, for the owner to read before it goes in: privileged first, plainly."""
    changing = info.get("changing", [])
    plain = [c for c in info.get("capabilities", []) if c not in changing]
    notes = {"storage": f"it keeps files on the unit, in its own folder data/{info['id']}/, with no limit of size (it can fill the drive)",
             "screen-set": "it can set the screen's safe area for every page (never less than half the screen)"}
    lines = []
    if info.get("privileged"):
        lines.append("PRIVILEGED: runs outside isolation" + (f": {reason}" if reason else "")
                     + ". Nothing fences it: it can do anything JimOS's own code can, and a fault in it restarts the "
                       "unit. Install it only if you trust where it came from.")
    else:
        lines.append("isolated: it can't reach the hardware or JimOS's memory; a fault stops the module alone")
    lines.append(f"services: {', '.join(plain) or 'none'}")
    lines += [f"{c}: {notes.get(c, 'it changes something on the unit')}" for c in changing]
    return lines


def show_declares(info: dict, reason: str | None = None, old: dict | None = None) -> None:
    say(f"{info['id']} {info['version']} declares:")
    for line in declares_lines(info, reason):
        say(f"  {line}")
    if old is not None:
        more = wider_than(info, old)
        say(f"  beyond the {old.get('version', '?')} it replaces: {', '.join(more)}" if more else
            f"  nothing beyond the {old.get('version', '?')} it replaces")


def wider_than(info: dict, old: dict) -> list[str]:
    """What `info` declares beyond the file it replaces (issue #99): privileged where that one ran isolated, and each
    capability it didn't have."""
    more = ["PRIVILEGED"] if info.get("privileged") and not old.get("privileged") else []
    return more + [c for c in info.get("capabilities", []) if c not in old.get("capabilities", [])]


def agreed(info: dict, args: list[str], stdin=None, ask=input) -> int | None:
    """Issue #99 (the owner, 2026-12-18): a privileged module asks for a yes before it is written; --yes answers it;
    with no terminal to ask in, refused, naming the flag, never waiting. None: go on; else the exit status."""
    if not info.get("privileged") or "--yes" in args:
        return None
    stdin = stdin if stdin is not None else sys.stdin
    if not stdin.isatty():
        return fail(f"{info['id']} is PRIVILEGED: install asks for a yes, and there is no terminal to ask in. "
                    "Add --yes (-y) to install it anyway.", 1)
    try:
        answer = ask(f"Install {info['id']} {info['version']}, PRIVILEGED (outside isolation)? [y/N] ")
    except EOFError:
        answer = ""
    if answer.strip().lower() not in ("y", "yes"):
        return fail("not installed", 1)
    return None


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


SOURCES = "system/sources"  # issue #104: where each installed file came from, read by a module's help on the unit
SOURCES_HEAD = "# where each module file in modules/ came from, by its installer: id, version, CRC, from (issue #104)\n"


def sources_with(old: bytes | None, module_id: str, line: str | None) -> bytes:
    """system/sources with `module_id`'s line replaced by `line` (None: taken out), every other line kept."""
    kept = [ln for ln in (old or b"").decode("utf-8", "replace").splitlines()
            if ln.strip() and not ln.startswith("#") and ln.split(" ", 1)[0] != module_id]
    return (SOURCES_HEAD + "".join(f"{ln}\n" for ln in kept + ([line] if line else []))).encode()


def source_line(blob: bytes, info: dict, origin: str) -> str:
    """The file's line: its id, version and CRC (its header's, bytes 12..15: what the unit checks it by) and origin."""
    return f"{info['id']} {info['version']} {int.from_bytes(blob[12:16], 'little'):08x} {origin}"


def note_source(store, module_id: str, line: str | None) -> None:
    """system/sources brought up to date on the unit; a failure is said and passed over (the module is installed)."""
    try:
        try:
            old = store.pull(SOURCES)
        except OSError:
            old = None
        store.push(SOURCES, sources_with(old, module_id, line))
    except OSError as e:
        say(f"{SOURCES} not updated ({e}): the module's help won't say where it came from")


def install(path: Path, args: list[str]) -> int:
    blob = path.read_bytes()
    info = info_of(path)
    target = f"{info['folder']}{info['id']}.jmod"
    store = tool("jimos").Store("module install", args)
    try:
        old = store.pull(target)
    except OSError:
        old = None
    show_declares(info, reason_of(args), header_of(old) if old is not None else None)
    no = agreed(info, args)
    if no is not None:
        return no
    if old is not None:
        keep = OUT / "backup" / time.strftime(f"{info['id']}-%Y%m%d-%H%M%S.jmod")
        keep.parent.mkdir(parents=True, exist_ok=True)
        keep.write_bytes(old)
        say(f"the unit's {target} kept in {keep.relative_to(ROOT)}")
    try:
        store.push(target, blob)
    except OSError as e:
        return fail(f"install: {e}", 1)
    note_source(store, info["id"], source_line(blob, info, "this computer"))
    how = "PRIVILEGED (outside isolation)" if info["privileged"] else "isolated"
    say(f"{target}: {info['id']} {info['version']} installed, {how}: the unit loads it now, and at every start")
    return 0


def remove(module_id: str, args: list[str]) -> int:
    store = tool("jimos").Store("module remove", args)
    if any(name == f"{module_id}.jmod" for name, _, d in store.list(FOLDER) if not d):
        path = f"{FOLDER}/{module_id}.jmod"
        if store.command(path, tool("jimos").REMOVE):
            return fail(f"remove: {path}: refused", 1)
        note_source(store, module_id, None)
        say(f"{path} removed: the unit unloads it")
        return 0
    return fail(f"remove: no {module_id}.jmod in the unit's modules folder", 1)


def runs_line(info: dict) -> str:
    """How the unit runs the file `info` describes, and what it declares that keeps or changes something there."""
    changing = info.get("changing", [])
    return ("PRIVILEGED" if info["privileged"] else "isolated") + (f"  has: {' '.join(changing)}" if changing else "")


def unit_line(module_id: str, args: list[str]) -> str:
    """`jimos module info DIR --target device`: the unit's file of that id."""
    store = tool("jimos").Store("module info", args)
    path = next((p for p, _ in files_on(store) if p.endswith(f"/{module_id}.jmod")), None)
    about = header_of(store.pull(path)) if path else None
    if not about:
        return "not installed"
    return f"{about['version']}  {about['crc']}  {runs_line(about)}"


def list_device(args: list[str]) -> int:
    store = tool("jimos").Store("module list", args)
    for name, _, is_dir in store.list(FOLDER):
        if is_dir or not name.endswith(".jmod"):
            print(f"{FOLDER}/{name}  (ignored: the unit loads only .jmod files in {FOLDER}/ itself)")
    files = files_on(store)
    for path, size in files:
        info = header_of(store.pull(path))
        if not info:
            print(f"{path}  {size}  (not a module file)")
            continue
        print(f"{path}  {size}  {info['version']}  {info['crc']}  {runs_line(info)}")
    print(f"{len(files)} module files")
    return 0


def info(name: str, args: list[str]) -> int:
    status = tool("mkjmod").main(["mkjmod", "info", name] + (["--json"] if "--json" in args else []))
    if "--json" in args:
        return status
    for line in declares_lines(info_of(Path(name))):
        print(f"{'':14} {line}")
    return status


def main(args: list[str]) -> int:
    if not args or args[0] in ("-h", "--help"):
        print(__doc__)
        return 0 if args else 2
    verb, rest = args[0], ["--yes" if a == "-y" else a for a in args[1:]]
    for a in rest:
        if a.startswith("--") and a not in OPTIONS:
            return fail(f"no option {a}")
    names = positional(rest)
    target = option(rest, "--target", "device")
    if verb == "push" and len(names) == 1:
        return push_sim(names[0], rest) if target == "sim" else push_device(built(names[0]), rest)
    if verb == "install" and len(names) == 1:
        return install_sim(names[0], rest) if target == "sim" else install(built(names[0]), rest)
    if verb == "remove" and len(names) == 1:
        return remove_sim(names[0], rest) if target == "sim" else remove(names[0], rest)
    if verb == "list" and target == "device":
        return list_device(rest)
    if verb == "info" and len(names) == 1:
        return info(names[0], rest)
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
