#!/usr/bin/env python3
"""test_modcheck: the code's check of a module file (E250, ADR 0019), with deliberately bad objects.

  test_modcheck.py [BFIN_BUILD [HOST_BUILD]]      (defaults: build/bfin-sim, build/host)

For each bad source below (assembly, or C that compiles to what is refused), a module is made of a good one's objects
(the core's test effect, tests/modules/gain.c: no module a person would install, so none can fail this) and the bad
object, as tools/mkjmod.py makes any module file. Then:
  - mkjmod's own check (scan_code) must refuse it, naming what the source holds;
  - built without that check, its file must be refused by the loader's check (core/os/src/modfile.c's
    jim_modfile_scan, run on this computer by jimos-modcheck), in the same words.
The good module alone must pass both, and so must every module file of the bundled set (BFIN_BUILD/jmod/*.jmod).

The bad files stay in BFIN_BUILD/badjmod/NAME.jmod: push one to a unit (`jimos module push FILE.jmod`) to see the
loader refuse it there (docs/_further-reading/experiments, E250). Nothing here reaches a device.
"""
from __future__ import annotations

import importlib.util
import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# (name, the source's suffix, the source, what the refusal must say)
CASES = [
    ("rti", "S", "RTI;", "RTI at"),
    ("rtx", "S", "RTX;", "RTX at"),
    ("rtn", "S", "RTN;", "RTN at"),
    ("rte", "S", "RTE;", "RTE at"),
    ("idle", "S", "IDLE;", "IDLE at"),
    ("cli", "S", "CLI R0;", "CLI at"),
    ("sti", "S", "STI R0;", "STI at"),
    ("raise", "S", "RAISE 5;", "RAISE at"),
    ("excpt", "S", "EXCPT 3;", "EXCPT at"),
    ("csync", "S", "CSYNC;", "CSYNC at"),
    ("ssync", "S", "SSYNC;", "SSYNC at"),
    ("testset", "S", "TESTSET (P0);", "TESTSET at"),
    ("iflush", "S", "IFLUSH [P0];", "IFLUSH at"),
    # anomaly 05000443's own case: IFLUSH at a hardware loop's end
    ("iflush_loop", "S", "P1 = 4; LSETUP (1f, 1f) LC0 = P1;\n1: IFLUSH [P0++];", "IFLUSH at"),
    ("flush", "S", "FLUSH [P0];", "FLUSH at"),
    ("flushinv", "S", "FLUSHINV [P0];", "FLUSHINV at"),
    ("syscfg", "S", "R0 = 6; SYSCFG = R0;", "a move of a system register at"),
    ("seqstat", "S", "R0 = SEQSTAT;", "a move of a system register at"),
    ("usp", "S", "USP = P0;", "a move of a system register at"),
    ("reti_push", "S", "[--SP] = RETI;", "a push or pop of a system register at"),
    ("retx_pop", "S", "RETX = [SP++];", "a push or pop of a system register at"),
    ("mmr_load", "S", "P0.H = 0xFFC0; P0.L = 0x0100; R0 = W[P0] (Z);", "an address in the processor's registers at"),
    ("mmr_store", "S", "P1.H = 0xFFE0; P1.L = 0x2104; R0 = 0; [P1] = R0;", "an address in the processor's registers at"),
    ("mmr_index", "S", "I0.H = 0xFFC0; I0.L = 0x3700; R0 = [I0];", "an address in the processor's registers at"),
    # C that reads SWRST, and C that writes the interrupt mask: what the compiler makes of an MMR's address
    ("mmr_c_read", "c", "unsigned jim_bad(void);\nunsigned jim_bad(void) { return *(volatile unsigned short *)0xFFC00100u; }\n",
     "an address in the processor's registers at"),
    ("mmr_c_write", "c", "void jim_bad(void);\nvoid jim_bad(void) { *(volatile unsigned *)0xFFE02104u = 0; }\n",
     "an address in the processor's registers at"),
    # a jump out of the module (JUMP.S -4096, as a raw word: the assembler would want a label),
    # and one into the middle of a 32-bit instruction (JUMP.S +4, raw: over half of the next one)
    ("jump_out", "S", ".dw 0x2800;", "a jump, call or loop to outside its code or into an instruction at"),
    ("jump_into", "S", ".dw 0x2002; R0.L = 0x0011;", "a jump, call or loop to outside its code or into an instruction at"),
    # a call of a core function by its address, around the export table (JUMP.L far before the module, raw)
    ("call_around", "S", ".dw 0xE3F0; .dw 0x0000;", "a jump, call or loop to outside its code or into an instruction at"),
]

ASM = """    .text
    .align 4
    .global _jim_bad
    .type _jim_bad, STT_FUNC
_jim_bad:
    %s
    RTS;
    .size _jim_bad, . - _jim_bad
"""


def load(name: str):
    spec = importlib.util.spec_from_file_location(name, ROOT / "tools" / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def main(argv: list[str]) -> int:
    build = Path(argv[1] if len(argv) > 1 else ROOT / "build" / "bfin-sim").resolve()
    host = Path(argv[2] if len(argv) > 2 else ROOT / "build" / "host").resolve()
    modcheck = host / "tools" / "modcheck" / "jimos-modcheck"
    mk = load("mkjmod")
    gcc = mk.tool("gcc")
    if not Path(gcc).exists() or not modcheck.exists():
        print("test_modcheck: skipped (no Blackfin toolchain, or no host build's jimos-modcheck)")
        return 0
    src_dir = ROOT / "tests" / "modules"  # the test effect: its source, the build's library and manifest of it
    lib = build / "tests" / "modules" / "libjim_test_gain.a"
    good = mk.lib_objects(build, lib)
    manifest = json.loads((build / "tests" / "modules" / "manifest" / "gain.json").read_text())
    out_dir = build / "badjmod"
    out_dir.mkdir(parents=True, exist_ok=True)
    mk.stack_depth_sdk = lambda *a, **k: {}  # the stack isn't what is tested here (an assembly object has no graph)
    failures = []

    def loader_says(path: Path) -> tuple[int, str]:
        done = subprocess.run([str(modcheck), str(path)], capture_output=True, text=True)
        return done.returncode, done.stdout.strip().split(": ", 1)[-1]

    def make(name: str, objects: list[str], checked: bool) -> Path:
        out, _ = mk.build_jmod(src_dir, out_dir / f"{name}.jmod", out_dir / "work" / name, manifest, None, "0.0.0",
                               objects=objects, checked=checked)
        return out

    # the good module alone: both checks pass
    try:
        code, said = loader_says(make("good", good, True))
        if code != 0:
            failures.append(f"good: the loader's check refused the good module: {said}")
    except mk.Refused as e:
        failures.append(f"good: mkjmod refused the good module: {e}")

    for name, suffix, source, expected in CASES:
        work = out_dir / "work" / name
        work.mkdir(parents=True, exist_ok=True)
        src = work / f"bad.{suffix}"
        src.write_text(ASM % source if suffix == "S" else source)
        obj = work / "bad.obj"
        done = subprocess.run([gcc, "-mcpu=bf524-any", "-ffreestanding", "-O2", "-c", str(src), "-o", str(obj)],
                              capture_output=True, text=True)
        if done.returncode:
            failures.append(f"{name}: its source didn't build: {done.stderr.strip()}")
            continue
        try:
            make(name, good + [str(obj)], True)
            failures.append(f"{name}: mkjmod let it through")
        except mk.Refused as e:
            if expected not in str(e):
                failures.append(f"{name}: mkjmod refused it, but for another reason: {e}")
        try:
            path = make(name, good + [str(obj)], False)
        except mk.Refused as e:
            failures.append(f"{name}: couldn't be built even unchecked: {e}")
            continue
        code, said = loader_says(path)
        if code != 1 or expected not in said:
            failures.append(f"{name}: the loader's check said {said!r} (exit {code}), not a refusal with {expected!r}")
        else:
            print(f"  {name:12} {said}")

    files = sorted((build / "jmod").glob("*.jmod"))
    if files:
        done = subprocess.run([str(modcheck), *map(str, files)], capture_output=True, text=True)
        for line in done.stdout.splitlines():
            if not line.endswith(": ok"):
                failures.append(f"the bundled set: {line}")
        print(f"  the loader's check passes {len(files)} module files of {build.name}/jmod"
              if done.returncode == 0 else "  the bundled set: refused files")
    for f in failures:
        print(f"test_modcheck: FAIL: {f}", file=sys.stderr)
    if not failures:
        print(f"test_modcheck: {len(CASES)} bad objects refused by mkjmod and by the loader's check, in the same words")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
