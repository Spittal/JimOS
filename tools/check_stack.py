#!/usr/bin/env python3
"""The stack's worst case, from the compiler's call graph (issue #34).

The Blackfin build is compiled with -fcallgraph-info=su (cmake/toolchain-bfin-elf.cmake): each unit writes a .ci file,
every function's calls. This reads the ones linked into an image, joins them, and finds each root's deepest path. A
function's frame is read from its prologue in the image's disassembly (the registers it pushes, LINK's frame plus the
8 bytes LINK itself pushes, any SP += -n): the compiler's own figure leaves out the saved registers, RETS and FP and
the outgoing argument area on the Blackfin (60-80 bytes a function, 2026-12-08), and the unit used more than its sum.
The roots:

- the main loop (`main`, at IVG15; crt0.S pushes RETI, so interrupts nest on it);
- each interrupt handler (`interrupt_handler`), on top of the main loop. A handler that doesn't push RETI runs with
  interrupts globally disabled (Blackfin Processor Programming Reference rev 2.2, "Non-nested Interrupts", p. 4-60),
  so only one handler is on the stack at a time: the worst case is the main loop + the deepest handler. A handler
  that pushes RETI fails the check until this model covers it;
- a handler's saved registers, counted from its prologue in the disassembly (the compiler's frame leaves them out);
- the vectors written in assembly (tools/stack_calls.json's "vectors", issue #119), from their machine code: an
  interrupt's counts as a handler; the exception's (EVT3) and the NMI's can come on top of anything, a handler
  included. Those two run when the unit is already failing (a fault, a hang): the worst case with both on top must
  fit the stack, but needn't keep the margin. What the crash path runs on its own stack is held to that stack's size.

A call through a pointer counts as the deepest of what it can call: for a jim_module field (process, draw...), every
module's function in that field, from the descriptors; anything else from tools/stack_calls.json. An unlisted one, a
recursion or a dynamic frame fails, named. Assembly routines (no .ci) count by tools/stack_calls.json's "assembly".

  check_stack.py BUILD_DIR [IMAGE] [--margin BYTES] [--why] [--top N] [--from FUNCTION]

IMAGE is the target's path in the build (default platform/op1/jimos-os.elf). Exit 1 if the worst case leaves less than
the margin of the 4 KB stack (default 400 bytes, docs/drawing.md), or something can't be counted.
"""
import json
import os
import re
import subprocess
import sys

STACK_BYTES = 4096 - 16  # op1.ld: __stack_top = the scratchpad's end - 16
NODE = re.compile(r'^node: \{ title: "([^"]+)" label: "([^"]*)"')
EDGE = re.compile(r'^edge: \{ sourcename: "([^"]+)" targetname: "([^"]+)" label: "([^"]*)"')
SIZE = re.compile(r'\\n(\d+) bytes \(([a-z,]+)\)')
CALLED = re.compile(r'([A-Za-z_]\w*)\s*(?:\[[^\]]*\])?\s*\(')
INDIRECT = "__indirect_call"
HERE = os.path.dirname(os.path.realpath(__file__))
ROOT = os.path.dirname(HERE)  # real paths, as the compiler records them (a checkout under /tmp is /private/tmp's)
# In the SDK (tools/jimos_sdk.py: this file in DIR/tools beside DIR/sdk.json) the toolchain is where sdk.json says (DIR/toolchain), the
# module ABI's header is DIR/include, and the module files' stack limits are DIR/lib/stacks.json's.
SDK = os.path.join(ROOT, "sdk.json")
if os.path.exists(SDK):
    TOOLS = os.path.join(ROOT, json.load(open(SDK))["toolchain"], "bin", "bfin-elf-")
else:
    TOOLS = os.path.join(ROOT, ".cache/toolchain/bfin/bin/bfin-elf-")


def ninja_objects(build, target):
    """The object files a target links, its libraries' included."""
    out = subprocess.run(["ninja", "-C", build, "-t", "commands", target], capture_output=True, text=True, check=True)
    link = out.stdout.strip().splitlines()[-1].split()
    objs, libs = [], []
    for w in link:
        if w.endswith(".obj"):
            objs.append(w)
        elif w.endswith(".a") and not w.startswith("-"):
            libs.append(w)
    for lib in libs:
        out = subprocess.run(["ninja", "-C", build, "-t", "commands", lib], capture_output=True, text=True)
        if out.returncode == 0 and out.stdout.strip():
            objs += [w for w in out.stdout.strip().splitlines()[-1].split() if w.endswith(".obj")]
    return [os.path.join(build, o) for o in dict.fromkeys(objs)]


class Graph:
    def __init__(self):
        self.frames, self.kinds, self.calls, self.where = {}, {}, {}, {}
        self.handlers = []

    def read(self, ci):
        for line in open(ci, encoding="utf-8", errors="replace"):
            m = NODE.match(line)
            if m:
                title, label = m.groups()
                title = canon(title)
                s = SIZE.search(label)
                if s:
                    self.frames[title] = int(s.group(1))
                    self.kinds[title] = s.group(2)
                    parts = label.split("\\n")
                    self.where[title] = canon_at(parts[1]) if len(parts) > 1 else ""
                continue
            m = EDGE.match(line)
            if m:
                src, dst, at = m.groups()
                self.calls.setdefault(canon(src), []).append((canon(dst), canon_at(at)))


def canon(title):
    """FILE:NAME with FILE as a real path (the compiler writes the path it was given: /tmp is /private/tmp)."""
    if title.startswith("/") and ":" in title:
        f, fn = title.rsplit(":", 1)
        return os.path.realpath(f) + ":" + fn
    return title


def canon_at(at):
    """FILE:LINE:COL with FILE as a real path."""
    if at.startswith("/") and at.count(":") >= 2:
        f, line, col = at.rsplit(":", 2)
        return os.path.realpath(f) + ":" + line + ":" + col
    return at


def rel(path):
    return os.path.relpath(os.path.realpath(path), ROOT) if os.path.isabs(path) else path


def title_for(name, g):
    """FILE:NAME (a static function, FILE relative to the repo) or NAME, as the graph titles it."""
    if ":" in name:
        f, fn = name.rsplit(":", 1)
        t = os.path.join(ROOT, f) + ":" + fn
        return t if t in g.frames else (fn if fn in g.frames else t)
    return name


def module_fields():
    path = os.path.join(ROOT, "core/engine/include/jim/module.h")
    text = open(path if os.path.exists(path) else os.path.join(ROOT, "include/jim/module.h")).read()
    body = text[text.index("typedef struct jim_module {"):text.index("} jim_module;")]
    return set(re.findall(r"\(\*([a-z_]+)\)", body))


def descriptors(g, fields):
    """field -> the graph's titles of every module's function in it, from `const jim_module NAME = {...}`."""
    by_field = {f: set() for f in fields}
    for title, where in g.where.items():
        pass
    files = {w.rsplit(":", 2)[0] for w in g.where.values() if w}
    for path in files:
        if not path.endswith(".c") or not os.path.exists(path):
            continue
        src = open(path, encoding="utf-8", errors="replace").read()
        for m in re.finditer(r"const jim_module \w+ = \{(.*?)\n\};", src, re.S):
            for field, fn in re.findall(r"\.([a-z_]+)\s*=\s*([A-Za-z_]\w*)", m.group(1)):
                if field in by_field:
                    t = path + ":" + fn
                    by_field[field].add(t if t in g.frames else fn)
    return by_field


def module_file_stacks():
    """jim/modfile.h's JIM_MODFILE_STACKS: field -> the stack a module file's callback may take (ADR 0018)."""
    path = os.path.join(ROOT, "core/os/include/jim/modfile.h")
    if not os.path.exists(path):  # the SDK's copy of them
        return json.load(open(os.path.join(ROOT, "lib", "stacks.json")))["limits"]
    text = open(path).read()
    fields = re.search(r"#define JIM_MODFILE_FIELDS \d+u /\*(.*?)\*/", text, re.S).group(1).replace("*", " ").split()
    values = [int(v) for v in re.search(r"#define JIM_MODFILE_STACKS\s*\\?\s*\{([^}]*)\}", text).group(1).split(",")]
    if len(fields) != len(values):
        raise SystemExit("check_stack: jim/modfile.h's JIM_MODFILE_STACKS doesn't match its fields")
    return dict(zip(fields, values))


def isolated_module_stacks():
    """E331: field -> the stack an ISOLATED module file's callback may take: its own user stack, the audio path's for a
    callback the audio path may make (JIM_MODFILE_AUDIO_FIELDS), the main loop's for any other, less the call's frame
    (jim/modfile.h). A privileged module's are module_file_stacks(): it runs on the core's stack."""
    path = os.path.join(ROOT, "core/os/include/jim/modfile.h")
    if not os.path.exists(path):  # the SDK's copy of them
        table = json.load(open(os.path.join(ROOT, "lib", "stacks.json")))
        return table.get("isolated", table["limits"])  # an SDK from before E331: the privileged limits
    text = open(path).read()

    def value(name):
        m = re.search(rf"#define {name} \(?(\d+)u(?: \* (\d+)u\))?", text)
        return int(m.group(1)) * (int(m.group(2)) if m.group(2) else 1)

    audio, main = value("JIM_MODFILE_STACK_ISOLATED_AUDIO"), value("JIM_MODFILE_STACK_ISOLATED_MAIN")
    frame = value("JIM_MODFILE_CALL_FRAME")
    bits = int(re.search(r"#define JIM_MODFILE_AUDIO_FIELDS (0x[0-9A-Fa-f]+)u", text).group(1), 16)
    return {field: (audio if bits >> i & 1 else main) - frame for i, field in enumerate(module_file_stacks())}


def with_module_files(g, by_field):
    """ADR 0018: a module file loaded while the OS runs isn't in the image, so every field also counts as one whose
    callback takes exactly what a module file may there (jim/modfile.h; tools/mkjmod.py and the loader refuse a
    module over it)."""
    for field, limit in module_file_stacks().items():
        title = f"(a module file's {field})"
        g.frames[title] = limit
        g.kinds[title] = "static"
        by_field.setdefault(field, set()).add(title)
    return by_field


PUSH_MULTI = re.compile(r"\[--SP\] = \((?:R7:(\d))?(?:, )?(?:P5:(\d))?\)")
SP_DOWN = re.compile(r"SP \+= -(0x[0-9a-f]+|\d+);")
LINK = re.compile(r"LINK (0x[0-9a-f]+);")


class Image:
    """The image's functions: where each is (a static one under its file), and its prologue's stack."""

    def __init__(self, elfs):
        """`elfs`: the image, or several (the image and a module file's object, ADR 0018: tools/mkjmod.py)."""
        tools = TOOLS
        self.first = {}  # FILE:NAME (static) or NAME (global) -> its first instructions
        self.code = {}  # the image's (the first ELF's) every instruction, by address: the vectors' walk
        self.addr = {}  # a global function's address in the image
        for n_elf, elf in enumerate([elfs] if isinstance(elfs, str) else elfs):
            syms = subprocess.run([tools + "readelf", "-s", "--wide", elf], capture_output=True, text=True,
                                  check=True).stdout
            at = {}  # FILE:NAME or NAME -> (section index, address)
            current = None
            for line in syms.splitlines():
                f = line.split()
                if len(f) < 8:
                    continue
                if f[3] == "FILE":
                    current = os.path.realpath(f[7]) if f[7].startswith("/") else f[7]
                elif f[3] == "FUNC" and f[7].startswith("_"):
                    name = f[7][1:]
                    at[(current + ":" + name) if f[4] == "LOCAL" else name] = (f[6], int(f[1], 16))
            dis = subprocess.run([tools + "objdump", "-d", "--no-show-raw-insn", elf], capture_output=True,
                                 text=True, check=True).stdout
            body = {}  # (section, address) -> its first instructions
            sections = {}  # a section's name -> its index (objdump names, readelf numbers)
            for line in subprocess.run([tools + "readelf", "-S", "--wide", elf], capture_output=True, text=True,
                                       check=True).stdout.splitlines():
                m = re.match(r"\s*\[\s*(\d+)\]\s+(\S+)", line)
                if m:
                    sections[m.group(2)] = m.group(1)
            sec, addr, lines = None, None, []
            for line in dis.splitlines():
                m = re.match(r"^Disassembly of section (\S+):$", line)
                if m:
                    sec = sections.get(m.group(1))
                    continue
                m = re.match(r"^([0-9a-f]+) <[^>]+>:$", line)
                if m:
                    if addr is not None:
                        body[addr] = lines
                    addr, lines = (sec, int(m.group(1), 16)), []
                elif addr is not None and "\t" in line:
                    text = line.split("\t", 1)[1]
                    if len(lines) < 40:
                        lines.append(text)
                    if n_elf == 0:
                        m = re.match(r"^\s*([0-9a-f]+):$", line.split("\t", 1)[0])
                        if m:
                            self.code[int(m.group(1), 16)] = text
            if addr is not None:
                body[addr] = lines
            for title, where in at.items():
                self.first.setdefault(title, body.get(where, []))
                if n_elf == 0 and ":" not in title:
                    self.addr[title] = where[1]
        keys = sorted(self.code)
        self.next = dict(zip(keys, keys[1:]))  # an instruction's address -> the next one's

    def prologue(self, title):
        """(bytes pushed before the body runs, whether RETI is pushed), or (None, None) if not in the image."""
        if title not in self.first:
            return None, None
        pushed, reti = 0, False
        for ins in self.first[title]:
            if ins.startswith(("RTS", "RTI", "RTN", "JUMP", "CALL", "IF ")):
                break
            if "[--SP] = RETI" in ins:
                reti = True
            m = PUSH_MULTI.search(ins)
            if m and (m.group(1) or m.group(2)):
                pushed += 4 * ((8 - int(m.group(1)) if m.group(1) else 0) + (6 - int(m.group(2)) if m.group(2) else 0))
                continue
            if "[--SP] =" in ins:
                pushed += 4
                continue
            m = LINK.search(ins)
            if m:
                pushed += int(m.group(1), 16) + 8
                continue
            m = SP_DOWN.search(ins)
            if m:
                pushed += int(m.group(1), 0)
        return pushed, reti


TARGET = re.compile(r"0x([0-9a-f]+) <_(\w+)(\+0x[0-9a-f]+)?>")
RETURNS = ("RTS", "RTI", "RTX", "RTN", "RTE")


def vector_stack(image, entry, is_c, problems):
    """An assembly vector's stack (issue #119), from its machine code: every instruction it can reach from `entry`,
    following its jumps and its calls into code that isn't a C function, until a return. The pushes it can reach are
    summed (a bound: each path pushes no more than all of them), and the C functions it calls are counted by their own
    deepest, by the caller. A stack switch (SP.H/SP.L = a constant: the crash path's own stack) begins a second count,
    the own stack's; SP loaded from memory is a return to a frame already counted, and ends the walk.
    Returns (bytes on the stack it was entered on, its C calls there, bytes on its own stack, its C calls there)."""
    if entry not in image.addr:
        problems.append(f"the vector {entry} isn't in the image (renamed? tools/stack_calls.json's \"vectors\")")
        return 0, set(), 0, set()
    pushed, calls = [0, 0], [set(), set()]
    seen, todo = set(), [(image.addr[entry], 0)]
    while todo:
        at, own = todo.pop()
        if (at, own) in seen or at not in image.code:
            continue
        seen.add((at, own))
        ins = image.code[at]
        nxt = image.next.get(at)
        word = ins.split(None, 1)[0].rstrip(";") if ins.split() else ""
        m = PUSH_MULTI.search(ins)
        if m and (m.group(1) or m.group(2)):
            pushed[own] += 4 * ((8 - int(m.group(1)) if m.group(1) else 0) + (6 - int(m.group(2)) if m.group(2) else 0))
        elif "[--SP] =" in ins:
            pushed[own] += 4
        elif LINK.search(ins):
            pushed[own] += int(LINK.search(ins).group(1), 16) + 8
        elif SP_DOWN.search(ins):
            pushed[own] += int(SP_DOWN.search(ins).group(1), 0)
        if re.match(r"^SP\.[HL] = ", ins):
            own = 1
        elif re.match(r"^SP = ", ins):
            continue  # back to a frame already counted
        if word in RETURNS:
            continue
        t = TARGET.search(ins)
        if word.startswith(("JUMP", "CALL")) and "(" in ins.split(";")[0] and not t:
            problems.append(f"the vector {entry} jumps or calls through a pointer at 0x{at:x}: not counted")
            continue
        if word.startswith("CALL") and t and not t.group(3) and is_c(t.group(2)):
            calls[own].add(t.group(2))
        elif t and (word.startswith(("JUMP", "CALL")) or ins.startswith("IF ")):
            todo.append((int(t.group(1), 16), own))
        if word.startswith("JUMP"):
            continue  # unconditional: no way on
        if nxt is not None:
            todo.append((nxt, own))
    return pushed[0], calls[0], pushed[1], calls[1]


class Walk:
    def __init__(self, g, by_field, listed, assembly, image, recursion):
        self.g, self.by_field, self.listed, self.assembly = g, by_field, listed, assembly
        self.image, self.recursion = image, recursion
        self.recursion = {title_for(k, g): v for k, v in recursion.items()}
        self.bounded = list(self.recursion)
        self.memo, self.problems = {}, []
        self.line_cache = {}

    def source_line(self, at):
        f, line, _ = at.rsplit(":", 2)
        if f not in self.line_cache:
            self.line_cache[f] = open(f, encoding="utf-8", errors="replace").read().splitlines()
        lines = self.line_cache[f]
        n = int(line)
        return f, lines[n - 1] if 0 < n <= len(lines) else ""

    def pointer_targets(self, at):
        f, text = self.source_line(at)
        targets, named = [], False
        for name in CALLED.findall(text):
            key = rel(f) + " " + name
            if key in self.listed:
                targets += [title_for(t, self.g) for t in self.listed[key]]
                named = True
            elif name in self.by_field and re.search(r"(->|\.)\s*" + name + r"\s*(?:\[[^\]]*\])?\s*\(", text):
                targets += sorted(self.by_field[name])
                named = True
        if not named:
            self.problems.append(f"a call through a pointer not in tools/stack_calls.json: {rel(f)}:"
                                 f"{at.rsplit(':', 2)[1]}: {text.strip()}")
        return targets

    def deepest(self, fn, path=()):
        bound = self.recursion.get(fn)
        # a function's deepest depends only on how far each listed recursion has gone already on the path
        key = (fn, tuple(path.count(r) for r in self.bounded))
        if key in self.memo:
            return self.memo[key]
        if fn in path:
            if bound is None:
                self.problems.append("recursion: " + " -> ".join(short(p) for p in path[path.index(fn):] + (fn,)))
                return (0, [])
            if path.count(fn) >= bound:  # a listed recursion, at its listed depth: no deeper
                return (0, [])
        own = self.frame(fn)
        if own is None:
            own = self.assembly.get(fn)
            if own is None:
                self.problems.append(f"no frame known for {fn} (assembly? list it in stack_calls.json's \"assembly\")")
                own = 0
        elif "dynamic" in self.g.kinds.get(fn, ""):
            self.problems.append(f"a dynamic frame (alloca or a variable-length array): {short(fn)}")
        best = (0, [])
        for dst, at in self.g.calls.get(fn, []):
            for t in (self.pointer_targets(at) if dst == INDIRECT else [dst]):
                if t in self.unreached:
                    continue
                d = self.deepest(t, path + (fn,))
                if d[0] > best[0]:
                    best = d
        r = (own + best[0], [fn] + best[1])
        self.memo[key] = r
        return r

    def frame(self, fn):
        """The prologue's bytes; the compiler's figure if it's larger (never less than it says); None unknown."""
        real, _ = self.image.prologue(fn)
        said = self.g.frames.get(fn)
        if real is None:
            return said
        return max(real, said or 0)


def short(fn):
    if ":" in fn:
        f, name = fn.rsplit(":", 1)
        return f"{name} ({os.path.basename(f)})"
    return fn


def show(walk, total, path, prefix):
    print(f"{prefix}{total} bytes")
    for fn in path:
        f = walk.frame(fn)
        print(f"    {f if f is not None else walk.assembly.get(fn, 0):5d}  {short(fn)}")


def main(argv):
    args = [a for i, a in enumerate(argv[1:], 1) if not a.startswith("--") and argv[i - 1] not in ("--from", "--top", "--margin")]
    if not args:
        print(__doc__)
        return 2
    build = args[0]
    image = args[1] if len(args) > 1 else "platform/op1/jimos-os.elf"
    margin = int(argv[argv.index("--margin") + 1]) if "--margin" in argv else 400
    why = "--why" in argv
    listed_file = json.load(open(os.path.join(HERE, "stack_calls.json")))
    listed, assembly = listed_file.get("calls", {}), listed_file.get("assembly", {})
    recursion = listed_file.get("recursion", {})
    g = Graph()
    missing = []
    for obj in ninja_objects(build, image):
        ci = obj[:-4] + ".ci"
        if os.path.exists(ci):
            g.read(ci)
        elif obj.endswith(".c.obj"):
            missing.append(rel(obj))
    if missing:
        print(f"check_stack: no call graph for {len(missing)} units (built without -fcallgraph-info=su?): "
              f"{missing[0]}...")
        return 1
    elf = os.path.join(build, image)
    walk = Walk(g, with_module_files(g, descriptors(g, module_fields())), listed, assembly, Image(elf), recursion)
    walk.unreached = {title_for(k, g) for k in listed_file.get("unreached", {})}
    handlers = []  # (FILE:NAME, "interrupt" or "nmi")
    for path in {w.rsplit(":", 2)[0] for w in g.where.values() if w}:
        if os.path.exists(path):
            for kind, name in re.findall(r"__attribute__\(\((interrupt|nmi)_handler\)\)\s+(\w+)\s*\(",
                                         open(path, encoding="utf-8", errors="replace").read()):
                handlers.append((path + ":" + name, kind))
    main_total, main_path = walk.deepest("main")
    worst_handler, results = 0, []
    nmi = 0
    for h, kind in sorted(handlers):
        name = h.rsplit(":", 1)[1]
        pushed, reti = walk.image.prologue(h)
        if pushed is None:
            continue  # not linked into this image
        if reti:
            walk.problems.append(f"{name} pushes RETI (nests): not modelled; see issue #34")
        total, path = walk.deepest(h)
        results.append((name, total, pushed, path))
        if kind == "nmi":
            nmi = max(nmi, total)
        else:
            worst_handler = max(worst_handler, total)

    # The assembly vectors (issue #119): an interrupt's runs one at a time, as a C handler's does; the exception's
    # (EVT3) can come on top of anything, a handler included (a CPLB miss), and so can the NMI. Each from its machine
    # code; what a vector moves to a stack of its own (the crash report's) is held to that stack's size.
    vectors = listed_file.get("vectors", {})
    is_c = lambda name: name in g.frames  # noqa: E731
    exception, own_stacks = 0, []

    def on_stack(entry, kind):
        main_bytes, main_calls, own_bytes, own_calls = vector_stack(walk.image, entry, is_c, walk.problems)
        total = main_bytes + max((walk.deepest(c)[0] for c in main_calls), default=0)
        if own_bytes or own_calls:
            own_stacks.append((entry, own_bytes + max((walk.deepest(c)[0] for c in own_calls), default=0)))
        results.append((f"{entry} ({kind}, assembly)", total, main_bytes, []))
        return total

    for entry in vectors.get("interrupt", []):
        worst_handler = max(worst_handler, on_stack(entry, "interrupt"))
    for entry in vectors.get("exception", []):
        exception = max(exception, on_stack(entry, "exception"))
    worst = main_total + worst_handler
    free = STACK_BYTES - worst
    failing = worst + exception + nmi
    print(f"check_stack: the worst case {worst} of {STACK_BYTES} bytes (main loop {main_total} + the deepest "
          f"interrupt {worst_handler}), {free} free; the margin {margin}")
    print(f"check_stack: with an exception ({exception}) and the NMI ({nmi}) on top, {failing}: "
          f"{STACK_BYTES - failing} free (these run when the unit is already failing: they must fit, not keep the "
          f"margin)")
    own_size = vectors.get("own_stack_bytes", 0)
    for entry, used in own_stacks:
        print(f"check_stack: {entry}'s own stack {used} of {own_size} bytes")
        if used > own_size:
            walk.problems.append(f"{entry}'s own stack: {used} bytes, more than its {own_size}")
    if failing > STACK_BYTES:
        walk.problems.append(f"an exception and the NMI on the worst case overflow the stack by "
                             f"{failing - STACK_BYTES} bytes")
    if why or free < margin:
        show(walk, main_total, main_path, "  main loop: ")
        for name, total, pushed, path in results:
            show(walk, total, path, f"  {name}: ")
    if "--from" in argv:  # the deepest path from one function (what a call into it adds to its caller's depth)
        total, path = walk.deepest(argv[argv.index("--from") + 1])
        show(walk, total, path, f"  from {argv[argv.index('--from') + 1]}: ")
    if "--top" in argv:
        n = int(argv[argv.index("--top") + 1])
        for t, b in sorted(g.frames.items(), key=lambda kv: -kv[1])[:n]:
            print(f"    {b:5d}  {short(t)}")
    for p in dict.fromkeys(walk.problems):
        print("check_stack: " + p)
    return 1 if walk.problems or free < margin else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
