#!/usr/bin/env python3
"""The rules for hand-written assembly, checked (issue #118). Exit status 0 only if every routine keeps them.

usage:
  check_asm.py               every tracked .S and .s file, but the system code (EXEMPT)
  check_asm.py PATH...       those files, or every one under those folders (a module's: jimos module build)
  check_asm.py --self-test   tests/asm/*.S: each routine breaks the rule it names, and only that one

Each routine declares itself in a comment the checker reads:

  @jim-asm symbol=jim_fft_stage_half_bfin stack=28 reference=jim_fft_stage_half_portable test=tests/test_fft.c

and keeps these rules (the checker names each by its number):

  1. It declares itself: its symbol, the most it pushes below its caller's SP (a multiple of 4), its C reference
     and the test comparing them.
  2. The test exists and names both functions (the test, run in the Blackfin simulator, proves they agree).
  3. The calling convention: R4-R7, P3-P5, FP and RETS as found on every path to RTS; every L register zero;
     no hardware loop left armed (a jump out of an LSETUP body clears its LC first); ASTAT (its RND_MOD) written
     only from a saved copy.
  4. Ordinary instructions only: no RAISE, EXCPT, IDLE, CLI, STI, TESTSET, returns but RTS, cache or system
     instructions; no write to CYCLES, SYSCFG, SEQSTAT, USP or a return register; no memory-mapped register's
     address as a constant; no jump out of the routine.
  5. SP moved only by push, pop, LINK/UNLINK and SP += constant, never more than declared; no call or jump through
     a pointer.
  6. Sections .text and .rodata (.data and .bss only with data=yes); every global symbol a declared one.

What it reads is the source as written, so the preprocessor and assembler macros (#define, #include, .macro,
.include), which would hide what it checks, are refused. It checks a routine's shape, not what it computes: the
reference and its test do that. A memory-mapped register's address is caught as a constant (an address register's
high half 0xFFC0 or above, any hex literal 0xFFC00000 or above); one computed is not, and is for review.
"""
from __future__ import annotations

import re
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# The system code, which must use system instructions (the plan, issue #118), and the core's benchmarks (never
# shipped). tests/asm is the checker's own cases (--self-test).
EXEMPT = ("platform/op1/src/crt0.S", "platform/op1/src/crash_entry.S", "platform/op1/src/isolate_entry.S",
          "platform/bfin-sim/crt0.S", "bench/", "tests/asm/")

CALLEE_SAVED = ("R4", "R5", "R6", "R7", "P3", "P4", "P5", "FP")
L_REGS = ("L0", "L1", "L2", "L3")
# Kept as found on every path to RTS: the callee-saved registers, the return address, the L registers (zero in and
# out), ASTAT (its rounding mode). Each is "clean" while it holds the value it came in with.
TRACKED = CALLEE_SAVED + ("RETS",) + L_REGS + ("ASTAT",)
FORBIDDEN_INSN = ("RAISE", "EXCPT", "EMUEXCPT", "IDLE", "CLI", "STI", "TESTSET", "RTI", "RTX", "RTN", "RTE",
                  "CSYNC", "SSYNC", "FLUSH", "FLUSHINV", "IFLUSH", "PREFETCH")
FORBIDDEN_DEST = ("CYCLES", "CYCLES2", "SYSCFG", "SEQSTAT", "USP", "RETI", "RETX", "RETN", "RETE", "EMUDAT")
LOOP_REGS = ("LC0", "LC1", "LT0", "LT1", "LB0", "LB1")
ADDRESS_REGS = re.compile(r"^(P[0-5]|I[0-3]|B[0-3]|SP|FP)$")
MMR_BASE = 0xFFC00000
MAX_STACK = 4096  # a path past this is a stack growing in a loop

DIRECTIVES_OK = {".text", ".data", ".bss", ".section", ".global", ".globl", ".type", ".size", ".balign", ".align",
                 ".p2align", ".byte", ".short", ".hword", ".int", ".long", ".word", ".ascii", ".asciz", ".string",
                 ".space", ".zero", ".skip", ".file", ".ident", ".weak", ".local", ".comm", ".lcomm", ".set", ".equ"}
DIRECTIVES_REFUSED = {".macro", ".endm", ".rept", ".endr", ".irp", ".irpc", ".include", ".incbin", ".if", ".ifdef",
                      ".ifndef", ".else", ".endif", ".altmacro"}
DATA_DIRECTIVES = {".byte", ".short", ".hword", ".int", ".long", ".word", ".set", ".equ"}

ASSIGN = re.compile(r"^\s*(\([^)]*\)|\[[^\]]*\]|[A-Z][A-Z0-9_]*(?::[0-9])?(?:\.[LHB])?)\s*"
                    r"(=(?!=)|\+=|-=|<<=|>>>=|>>=|\*=|&=|\|=|\^=)")
MEM_MODIFY = re.compile(r"\[\s*(--)?\s*([A-Z]+[0-9]?)\s*(\+\+|--)?")
NUMBER = re.compile(r"(?<![\w.])(-?)(0X[0-9A-F]+|[0-9]+)(?![\w])")
LABEL = re.compile(r"^\s*([A-Za-z_.$][\w.$]*)\s*:(?![:0-9])")


@dataclass
class Item:
    kind: str  # "ins", "label", "dir", "pre"
    line: int
    text: str


@dataclass
class Decl:
    line: int
    attrs: dict[str, str]


@dataclass
class Routine:
    symbol: str
    decl: Decl
    items: list[Item] = field(default_factory=list)


class Problems:
    def __init__(self) -> None:
        self.found: list[tuple[str, int, str, int, str]] = []  # path, line, symbol, rule, message

    def add(self, path: str, line: int, symbol: str, rule: int, message: str) -> None:
        entry = (path, line, symbol, rule, message)
        if entry not in self.found:
            self.found.append(entry)


# ---- reading a file ----

def strip_comments(text: str) -> tuple[str, list[tuple[int, str]]]:
    """The source with /* */ and // comments blanked (lines kept), and every comment's lines with their numbers."""
    out, comments = [], []
    i, line = 0, 1
    while i < len(text):
        if text.startswith("/*", i):
            end = text.find("*/", i + 2)
            end = len(text) if end < 0 else end + 2
            body = text[i:end]
            for k, part in enumerate(body.split("\n")):
                comments.append((line + k, part))
            out.append("".join("\n" if ch == "\n" else " " for ch in body))
            line += body.count("\n")
            i = end
        elif text.startswith("//", i):
            end = text.find("\n", i)
            end = len(text) if end < 0 else end
            comments.append((line, text[i:end]))
            out.append(" " * (end - i))
            i = end
        else:
            if text[i] == "\n":
                line += 1
            out.append(text[i])
            i += 1
    return "".join(out), comments


def declarations(comments: list[tuple[int, str]]) -> list[Decl]:
    decls = []
    for line, text in comments:
        m = re.search(r"@jim-asm\s+(.*)", text)
        if m:
            attrs = dict(re.findall(r"(\w+)=(\S+)", m.group(1)))
            decls.append(Decl(line, attrs))
    return decls


def tokenize(source: str) -> list[Item]:
    """Directives and preprocessor lines (one a line), labels, and statements (up to each ;), in order."""
    items: list[Item] = []
    buf, start = "", 0

    def take_labels() -> None:
        nonlocal buf
        while True:
            m = LABEL.match(buf)
            if not m:
                return
            items.append(Item("label", start, m.group(1)))
            buf = buf[m.end():]

    for n, raw in enumerate(source.split("\n"), 1):
        stripped = raw.strip()
        if not buf.strip() and stripped.startswith("#"):
            items.append(Item("pre", n, stripped))
            continue
        if not buf.strip() and stripped.startswith(".") and not LABEL.match(stripped):
            items.append(Item("dir", n, stripped))
            continue
        for ch in raw + "\n":
            if not buf.strip() and not ch.isspace():
                start = n
            if ch == ";":
                take_labels()
                if buf.strip():
                    items.append(Item("ins", start, " ".join(buf.split())))
                buf = ""
            else:
                buf += ch
        take_labels()
    if buf.strip():
        items.append(Item("ins", start, " ".join(buf.split())))
    return items


def directive_name(text: str) -> tuple[str, str]:
    parts = text.split(None, 1)
    return parts[0].lower(), (parts[1] if len(parts) > 1 else "")


# ---- one statement ----

def split_top(text: str, sep: str) -> list[str]:
    """`text` split at `sep` where it is outside () and []."""
    out, depth, cur, i = [], 0, "", 0
    while i < len(text):
        ch = text[i]
        if ch in "([":
            depth += 1
        elif ch in ")]":
            depth -= 1
        if depth == 0 and text.startswith(sep, i):
            out.append(cur)
            cur, i = "", i + len(sep)
            continue
        cur += ch
        i += 1
    out.append(cur)
    return [p.strip() for p in out if p.strip()]


def multiple(spec: str) -> list[str]:
    """`R7:4, P5:3` as the order a push multiple stores them: R7 down, then P5 down."""
    regs = []
    for part in spec.split(","):
        m = re.fullmatch(r"\s*([RP])([0-7])\s*:\s*([0-7])\s*", part)
        if not m:
            return []
        hi, lo = int(m.group(2)), int(m.group(3))
        regs += [f"{m.group(1)}{k}" for k in range(hi, lo - 1, -1)]
    return regs


def value(token: str, negative: str) -> int:
    v = int(token, 16) if token.startswith("0X") else int(token)
    return -v if negative else v


@dataclass
class Effect:
    """What a statement does to the state the checker follows."""
    writes: list[str] = field(default_factory=list)  # registers given a value nobody tracked
    moves: list[tuple[str, str]] = field(default_factory=list)  # (dest, source): a register or "0"
    pushes: list[list[str]] = field(default_factory=list)  # per push statement: the registers, in store order
    pops: list[list[str]] = field(default_factory=list)  # per pop: the registers, in load order
    sp_add: int = 0
    link: int | None = None
    unlink: bool = False
    call: str | None = None
    flow: str = "next"  # next, jump, branch, rts
    target: str | None = None
    lsetup: tuple[str, str, str] | None = None  # start, end, LCn
    problems: list[tuple[int, str]] = field(default_factory=list)


def analyse(text: str) -> Effect:
    e = Effect()
    u = text.upper()
    words = set(re.findall(r"[A-Z_][A-Z0-9_]*", u))
    for w in FORBIDDEN_INSN:
        if w in words:
            e.problems.append((4, f"{w}: not an ordinary instruction"))
    if re.match(r"^LOOP(_BEGIN|_END)?\b", u):
        e.problems.append((3, "LOOP/LOOP_BEGIN: write hardware loops with LSETUP, which the checker follows"))
    m = re.match(r"^(IF\s+!?\s*CC\s+)?(JUMP|CALL)(\.[SLX])?\s*(.*?)(\s*\(\s*BP\s*\))?$", text, re.I)
    if m:
        kind, target = m.group(2).upper(), m.group(4).strip()
        if target.startswith("("):
            e.problems.append((5, f"{kind} through a pointer: the checker (and the stack check) can't follow it"))
            e.flow = "rts" if kind == "JUMP" else "next"
            return e
        if kind == "CALL":
            e.call = target
            e.writes += ["RETS", "R0", "R1", "R2", "R3", "P0", "P1", "P2"]
            return e
        e.flow, e.target = ("branch" if m.group(1) else "jump"), target
        return e
    if u == "RTS":
        e.flow = "rts"
        return e
    m = re.match(r"^LINK\s+(\d+|0X[0-9A-F]+)$", u)
    if m:
        e.link = value(m.group(1), "")
        return e
    if u == "UNLINK":
        e.unlink = True
        return e
    m = re.match(r"^LSETUP\s*\(\s*([\w.$]+)\s*,\s*([\w.$]+)\s*\)\s*(LC[01])\b", text, re.I)
    if m:
        e.lsetup = (m.group(1), m.group(2), m.group(3).upper())
        return e

    for part in split_top(text, "||"):
        pu = part.upper()
        # memory operands that move their base: [P0++], [--SP], [I0 ++ M0]
        for mm in MEM_MODIFY.finditer(pu):
            base = mm.group(2)
            if mm.group(1) or mm.group(3) or re.search(r"\[\s*" + base + r"\s*\+\+\s*[A-Z]", pu):
                if base != "SP":
                    e.writes.append(base)
        for piece in split_top(part, ","):
            pc = piece.upper()
            m = ASSIGN.match(pc)
            if not m:
                continue
            dest, op = m.group(1), m.group(2)
            rhs = pc[m.end():].strip()
            if dest == "[--SP]":
                if op != "=":
                    e.problems.append((5, f"{piece}: SP moved other than by push, pop, LINK or SP += constant"))
                regs = multiple(rhs.strip("() ")) if rhs.startswith("(") else [rhs.split()[0] if rhs else "?"]
                e.pushes.append(regs)
                continue
            if dest.startswith("["):
                if re.search(r"SP\s*(\+\+|--)|--\s*SP", dest):
                    e.problems.append((5, f"{piece}: SP moved other than by push, pop, LINK or SP += constant"))
                continue
            if rhs.startswith("[SP++]"):
                regs = multiple(dest.strip("()")) if dest.startswith("(") else [dest.split(".")[0]]
                e.pops.append(list(reversed(regs)) if dest.startswith("(") else regs)
                continue
            if re.search(r"\[\s*(SP\s*(\+\+|--)|--\s*SP)", rhs):
                e.problems.append((5, f"{piece}: SP moved other than by push, pop, LINK or SP += constant"))
            base = dest.split(".")[0]
            pair = re.fullmatch(r"([RA])([0-7]):([0-7])", base)
            regs = [f"{pair.group(1)}{k}" for k in range(int(pair.group(3)), int(pair.group(2)) + 1)] if pair \
                else [base]
            for reg in regs:
                if reg == "SP":
                    n = re.fullmatch(r"(-?)\s*(0X[0-9A-F]+|[0-9]+)", rhs)
                    if op in ("+=", "-=") and n:
                        e.sp_add += value(n.group(2), n.group(1)) * (1 if op == "+=" else -1)
                    else:
                        e.problems.append((5, f"{piece}: SP moved other than by push, pop, LINK or SP += constant"))
                    continue
                if reg in FORBIDDEN_DEST:
                    e.problems.append((4, f"{piece}: writes {reg}"))
                    continue
                zero = op == "=" and re.fullmatch(r"0\s*(\((X|Z)\))?", rhs) is not None
                source = rhs if op == "=" and re.fullmatch(r"[RP][0-7]", rhs) else None
                if reg in LOOP_REGS:
                    if reg.startswith("LC") and (zero or source):
                        e.moves.append((reg, "0" if zero else source))
                    else:
                        e.problems.append((3, f"{piece}: set a hardware loop with LSETUP (by hand only LCn = a "
                                              f"register holding 0)"))
                    continue
                if reg in L_REGS and (zero or source):
                    e.moves.append((reg, "0" if zero else source))
                    continue
                if zero:
                    e.moves.append((reg, "0"))
                    continue
                if (reg.startswith("RET") and reg != "RETS") or reg in ("SYSCFG",):
                    e.problems.append((4, f"{piece}: writes {reg}"))
                    continue
                e.writes.append(reg)
    return e


def mmr_constants(text: str) -> list[str]:
    """A memory-mapped register's address written as a constant: an address register's high half at 0xFFC0 or
    above, or any hex literal at 0xFFC00000 or above."""
    u = text.upper()
    found = []
    for m in re.finditer(r"\b([A-Z][A-Z0-9]*)\.H\s*=\s*(-?)\s*(0X[0-9A-F]+|[0-9]+)", u):
        v = value(m.group(3), m.group(2)) & 0xFFFF
        if v >= MMR_BASE >> 16 and (ADDRESS_REGS.match(m.group(1)) or m.group(3).startswith("0X")):
            found.append(f"{m.group(1)}.H = 0x{v:04X}")
    for m in re.finditer(r"0X[0-9A-F]+", u):
        if int(m.group(0), 16) >= MMR_BASE and int(m.group(0), 16) <= 0xFFFFFFFF:
            found.append(m.group(0).lower())
    return found


# ---- one routine, every path ----

@dataclass(frozen=True)
class State:
    stack: tuple  # ("slot", REG or None), ("junk",), ("link",)
    dirty: frozenset
    armed: frozenset
    zeros: frozenset  # registers known to hold 0 (so LC0 = R0 can clear a loop, L0 = R0 an L register)


def words(stack: tuple) -> int:
    return sum(1 for s in stack if s[0] != "link")


def check_routine(path: str, r: Routine, problems: Problems, notes: list[str]) -> int:
    """Follows every path through the routine; returns the most it pushed, in bytes."""
    ins = [i for i in r.items if i.kind == "ins"]
    at: dict[str, int] = {}
    pending: list[str] = []
    for it in r.items:
        if it.kind == "label":
            pending.append(it.text)
        elif it.kind == "ins":
            for name in pending:
                at[name] = len([x for x in r.items[:r.items.index(it)] if x.kind == "ins"])
            pending = []
    for name in pending:
        at[name] = len(ins)  # a label after the last instruction
    effects = [analyse(i.text) for i in ins]
    sym = r.symbol
    for i, e in zip(ins, effects):
        for rule, msg in e.problems:
            problems.add(path, i.line, sym, rule, msg)
        for found in mmr_constants(i.text):
            problems.add(path, i.line, sym, 4, f"a memory-mapped register's address as a constant ({found})")
        if e.call:
            notes.append(f"{path}:{i.line}: {sym} calls {e.call}: its stack is counted by check_stack.py, not here")

    # Hardware loops: the body's instruction range, by LSETUP's labels (the end label marks the last instruction).
    loops: list[tuple[int, int, str]] = []
    for i, e in zip(ins, effects):
        if e.lsetup:
            s, end, lc = e.lsetup
            if s not in at or end not in at:
                problems.add(path, i.line, sym, 3, f"LSETUP's labels {s}, {end} aren't both in the routine")
                continue
            loops.append((at[s], at[end], lc))
    back = {end: start for start, end, _ in loops}

    def leaving(src: int, dst: int) -> frozenset:
        return frozenset(lc for s, e2, lc in loops if s <= src <= e2 and not s <= dst <= e2)

    worst = 0
    entry = State((), frozenset(), frozenset(), frozenset())
    seen: set[tuple[int, State]] = set()
    work = [(0, entry)]
    stopped = False
    while work and not stopped:
        idx, st = work.pop()
        if (idx, st) in seen:
            continue
        seen.add((idx, st))
        if len(seen) > 20000:
            problems.add(path, r.decl.line, sym, 5, "too many paths to follow (a stack growing in a loop?)")
            break
        if idx >= len(ins):
            line = ins[-1].line if ins else r.decl.line
            problems.add(path, line, sym, 4, "runs off its end: every path ends in RTS")
            continue
        i, e = ins[idx], effects[idx]
        stack, dirty, armed, zeros = list(st.stack), set(st.dirty), set(st.armed), set(st.zeros)

        def pop_into(reg: str) -> None:
            if not stack or stack[-1][0] == "link":
                problems.add(path, i.line, sym, 5, f"pops {reg} from below its own frame")
                dirty.add(reg)
                return
            slot = stack.pop()
            if slot[0] == "slot" and slot[1] == reg:
                dirty.discard(reg)
            elif reg in TRACKED:
                dirty.add(reg)

        for regs in e.pushes:
            for reg in regs:
                stack.append(("slot", reg if reg in TRACKED and reg not in dirty else None))
        for regs in e.pops:
            for reg in regs:
                pop_into(reg)
        if e.link is not None:
            stack.append(("slot", "RETS" if "RETS" not in dirty else None))
            stack.append(("slot", "FP" if "FP" not in dirty else None))
            stack.append(("link",))
            stack += [("junk",)] * (e.link // 4)
            dirty.add("FP")
        if e.unlink:
            if ("link",) not in stack:
                problems.add(path, i.line, sym, 5, "UNLINK without a LINK")
            else:
                while stack.pop() != ("link",):
                    pass
                pop_into("FP")
                pop_into("RETS")
        if e.sp_add:
            if e.sp_add % 4:
                problems.add(path, i.line, sym, 5, f"SP += {e.sp_add}: not a multiple of 4")
            n = abs(e.sp_add) // 4
            if e.sp_add < 0:
                stack += [("junk",)] * n
            else:
                for _ in range(n):
                    if not stack or stack[-1][0] == "link":
                        problems.add(path, i.line, sym, 5, f"SP += {e.sp_add} moves SP above its own frame")
                        break
                    stack.pop()
        for regs in e.pops:
            zeros.difference_update(regs)
        for reg in e.writes:
            zeros.discard(reg)
            if reg in TRACKED:
                dirty.add(reg)
        for dest, source in e.moves:
            is_zero = source == "0" or source in st.zeros
            zeros.discard(dest)
            if is_zero:
                zeros.add(dest)
            if dest.startswith("LC"):
                if is_zero:
                    armed.discard(dest)
                else:
                    problems.add(path, i.line, sym, 3, f"{dest} = {source}: set a hardware loop with LSETUP (by "
                                                        f"hand only LCn = a register holding 0)")
            elif dest in TRACKED:
                (dirty.discard if is_zero and dest in L_REGS else dirty.add)(dest)
        depth = words(stack) * 4
        worst = max(worst, depth)
        if depth > MAX_STACK:
            problems.add(path, i.line, sym, 5, "the stack grows without end (a push in a loop?)")
            stopped = True
            continue
        nxt = State(tuple(stack), frozenset(dirty), frozenset(armed), frozenset(zeros))

        if e.flow == "rts":
            if e.problems and any(rule == 5 for rule, _ in e.problems):
                continue  # an indirect jump: reported, not followed
            inside = leaving(idx, -1)
            if inside:
                problems.add(path, i.line, sym, 3, f"returns from inside a hardware loop ({', '.join(sorted(inside))})")
            if words(stack):
                problems.add(path, i.line, sym, 5, f"returns with {words(stack) * 4} bytes still pushed")
            for reg in sorted(nxt.dirty):
                what = "not zero" if reg in L_REGS else "not as found"
                problems.add(path, i.line, sym, 3, f"returns with {reg} {what}")
            for lc in sorted(nxt.armed):
                problems.add(path, i.line, sym, 3, f"returns with the hardware loop on {lc} armed (left by a jump: "
                                                    f"{lc} = 0 first)")
            continue
        targets: list[int] = []
        if e.flow in ("jump", "branch"):
            if e.target not in at:
                problems.add(path, i.line, sym, 4, f"jumps to {e.target}, outside the routine (return by RTS)")
            else:
                targets.append(at[e.target])
        if e.flow in ("next", "branch"):
            targets.append(idx + 1)
            if idx in back:
                targets.append(back[idx])
        for t in targets:
            left = leaving(idx, t) if not (idx in back and t == idx + 1) else frozenset()
            if idx in back and t == idx + 1:
                left = leaving(idx, t) - {lc for s, e2, lc in loops if e2 == idx}
            work.append((t, State(nxt.stack, nxt.dirty, nxt.armed | left, nxt.zeros)))
    return worst


# ---- one file ----

def module_root(path: Path) -> Path | None:
    for parent in path.parents:
        if (parent / "module.json").exists():
            return parent
        if parent == ROOT:
            return None
    return None


def check_file(path: Path, problems: Problems, notes: list[str]) -> list[Routine]:
    rel = str(path.relative_to(ROOT)) if path.is_relative_to(ROOT) else str(path)
    text = path.read_text()
    source, comments = strip_comments(text)
    decls = declarations(comments)
    items = tokenize(source)
    by_symbol: dict[str, Decl] = {}
    for d in decls:
        sym = d.attrs.get("symbol")
        if not sym:
            problems.add(rel, d.line, "?", 1, "a declaration without symbol=")
            continue
        if sym in by_symbol:
            problems.add(rel, d.line, sym, 1, "declared twice")
        by_symbol[sym] = d
    data_ok = any(d.attrs.get("data") == "yes" for d in decls)

    # Directives: sections, globals, refused forms.
    section = ".text"
    globals_: dict[str, int] = {}
    for it in items:
        if it.kind == "pre":
            problems.add(rel, it.line, "-", 1, f"{it.text.split()[0]}: the preprocessor hides what the checker reads")
            continue
        if it.kind == "dir":
            name, args = directive_name(it.text)
            if name in DIRECTIVES_REFUSED:
                problems.add(rel, it.line, "-", 1, f"{name}: macros and includes hide what the checker reads")
            elif name not in DIRECTIVES_OK:
                problems.add(rel, it.line, "-", 6, f"{name}: a directive the checker doesn't know")
            if name in (".text", ".data", ".bss"):
                section = name
            elif name == ".section":
                section = args.split(",")[0].strip().strip('"')
            elif name in (".comm", ".lcomm"):
                if not data_ok:
                    problems.add(rel, it.line, "-", 6, f"{name}: .bss needs data=yes in the declaration")
            if name in (".global", ".globl", ".weak"):
                for g in args.split(","):
                    globals_[g.strip()] = it.line
            if name in DATA_DIRECTIVES:
                for found in mmr_constants(args):
                    problems.add(rel, it.line, "-", 4, f"a memory-mapped register's address as a constant ({found})")
            if name in (".text", ".data", ".bss", ".section"):
                ok = section == ".text" or section.startswith(".text.") or section == ".rodata" \
                    or section.startswith(".rodata.")
                if not ok and data_ok and (section in (".data", ".bss") or section.startswith((".data.", ".bss."))):
                    ok = True
                if not ok:
                    problems.add(rel, it.line, "-", 6, f"section {section}: .text and .rodata only "
                                                        f"(.data and .bss with data=yes)")
    for g, line in globals_.items():
        name = g[1:] if g.startswith("_") else g
        if name not in by_symbol:
            problems.add(rel, line, "-", 6, f"{g} is global but not declared (@jim-asm symbol={name} ...)")

    # The routines: from each declared symbol's label to its .size, or the next global's label.
    starts = {}
    for k, it in enumerate(items):
        if it.kind == "label" and it.text.startswith("_") and it.text[1:] in by_symbol:
            starts[it.text[1:]] = k
    global_labels = {k for k, it in enumerate(items) if it.kind == "label" and it.text in globals_}
    routines = []
    for sym, d in by_symbol.items():
        if sym not in starts:
            problems.add(rel, d.line, sym, 1, f"declared, but no label _{sym} in the file")
            continue
        if f"_{sym}" not in globals_:
            problems.add(rel, d.line, sym, 6, f"_{sym} is declared but not .global")
        k = starts[sym] + 1
        r = Routine(sym, d)
        while k < len(items):
            it = items[k]
            if it.kind == "dir" and directive_name(it.text)[0] == ".size":
                break
            if k in global_labels:
                break
            r.items.append(it)
            k += 1
        routines.append(r)
        check_decl(rel, path, r, problems)
        worst = check_routine(rel, r, problems, notes)
        try:
            declared = int(d.attrs.get("stack", ""), 0)
        except ValueError:
            continue
        if worst > declared:
            problems.add(rel, d.line, sym, 5, f"pushes {worst} bytes on its deepest path; declared stack={declared}")
    if not decls and any(it.kind == "ins" for it in items):
        problems.add(rel, 1, "-", 1, "assembly with no @jim-asm declaration")
    return routines


def check_decl(rel: str, path: Path, r: Routine, problems: Problems) -> None:
    d, sym = r.decl, r.symbol
    for key in ("stack", "reference", "test"):
        if key not in d.attrs:
            problems.add(rel, d.line, sym, 1, f"the declaration has no {key}=")
    stack = d.attrs.get("stack")
    if stack is not None:
        try:
            n = int(stack, 0)
            if n < 0 or n % 4:
                problems.add(rel, d.line, sym, 1, f"stack={stack}: a multiple of 4")
        except ValueError:
            problems.add(rel, d.line, sym, 1, f"stack={stack}: not a number")
    test, ref = d.attrs.get("test"), d.attrs.get("reference")
    if not test or not ref:
        return
    places = [ROOT / test]
    mod = module_root(path)
    if mod:
        places.insert(0, mod / test)
    found = next((p for p in places if p.is_file()), None)
    if not found:
        problems.add(rel, d.line, sym, 2, f"test={test}: no such file")
        return
    body = found.read_text()
    for name in (sym, ref):
        if not re.search(r"\b" + re.escape(name) + r"\b", body):
            problems.add(rel, d.line, sym, 2, f"test={test} doesn't name {name}")


# ---- the files ----

def tracked() -> list[Path]:
    out = subprocess.run(["git", "ls-files", "*.S", "*.s"], cwd=ROOT, stdout=subprocess.PIPE, text=True,
                         check=True).stdout.split()
    return [ROOT / p for p in out if not p.startswith(EXEMPT)]


def under(paths: list[str]) -> list[Path]:
    files = []
    for p in paths:
        q = Path(p).resolve()
        if q.is_dir():
            files += sorted(f for f in q.rglob("*") if f.suffix in (".S", ".s") and "build" not in f.parts)
        elif q.is_file():
            files.append(q)
        else:
            raise SystemExit(f"check_asm: no such file or folder: {p}")
    return files


def run(files: list[Path], quiet: bool = False) -> tuple[Problems, list[Routine]]:
    problems, notes, routines = Problems(), [], []
    for f in files:
        routines += check_file(f, problems, notes)
    if not quiet:
        for n in notes:
            print(n)
    return problems, routines


def report(problems: Problems, files: list[Path], routines: list[Routine]) -> int:
    for path, line, sym, rule, msg in problems.found:
        print(f"{path}:{line}: {sym}: rule {rule}: {msg}")
    status = "FAILED" if problems.found else "passed"
    print(f"assembly rules (issue #118): {len(routines)} routines in {len(files)} files, "
          f"{len(problems.found)} problems: {status}")
    return 1 if problems.found else 0


def self_test() -> int:
    """tests/asm/*.S: each routine says what it breaks (@jim-asm-expect rule=N, or none), and each file what it breaks
    outside its routines (@jim-asm-expect-file); the checker must find exactly those rules broken. Then each file is
    assembled, when the toolchain is here, so the forms the checker reads are ones the assembler takes."""
    failures, count = 0, 0
    gcc = ROOT / ".cache" / "toolchain" / "bfin" / "bin" / "bfin-elf-gcc"
    for cases in sorted((ROOT / "tests" / "asm").glob("*.S")):
        text = cases.read_text()
        expect: dict[str, set[int]] = {"-": set()}
        for m in re.finditer(r"@jim-asm symbol=(\w+)[^\n]*\n[^@]*?@jim-asm-expect\s+(none|rule=[\d,]+)", text):
            expect[m.group(1)] = set() if m.group(2) == "none" else {int(x) for x in m.group(2)[5:].split(",")}
        m = re.search(r"@jim-asm-expect-file\s+rule=([\d,]+)", text)
        if m:
            expect["-"] = {int(x) for x in m.group(1).split(",")}
        problems, routines = run([cases], quiet=True)
        got: dict[str, set[int]] = {}
        for _, _, sym, rule, _ in problems.found:
            got.setdefault(sym, set()).add(rule)
        names = [r.symbol for r in routines] + ["-"]
        for sym in names:
            count += 1
            if sym not in expect:
                print(f"self-test: {cases.name}: {sym} has no @jim-asm-expect")
                failures += 1
            elif got.get(sym, set()) != expect[sym]:
                print(f"self-test FAILED: {cases.name}: {sym}: expected rules {sorted(expect[sym]) or 'none'}, "
                      f"got {sorted(got.get(sym, set())) or 'none'}")
                for q in problems.found:
                    if q[2] == sym:
                        print(f"    {q[0]}:{q[1]}: rule {q[3]}: {q[4]}")
                failures += 1
        for sym in set(got) - set(names):
            print(f"self-test FAILED: {cases.name}: a problem outside any case: {sym}: {sorted(got[sym])}")
            failures += 1
        if gcc.exists():
            out = subprocess.run([str(gcc), "-c", "-x", "assembler-with-cpp", str(cases), "-o", "/dev/null"],
                                 cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            if out.returncode:
                print(f"self-test FAILED: {cases.name} doesn't assemble:\n" + out.stdout)
                failures += 1
    print(f"assembly rules self-test: {count} cases, {failures} failures")
    return 1 if failures else 0


def main(argv: list[str]) -> int:
    if argv[1:] == ["--self-test"]:
        return self_test()
    if any(a.startswith("-") for a in argv[1:]):
        print(__doc__)
        return 2
    files = under(argv[1:]) if argv[1:] else tracked()
    problems, routines = run(files)
    return report(problems, files, routines)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
