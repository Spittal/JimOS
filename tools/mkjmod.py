#!/usr/bin/env python3
"""mkjmod: a module's Blackfin object into a module file, a .jmod (ADR 0018; the format: core/os/include/jim/modfile.h).

  mkjmod.py build DIR [--out FILE] [--build BUILD] [--manifest JSON] [--descriptor JSON] [--version X.Y.Z] [--lib LIB]
  mkjmod.py host LIB --manifest JSON --out FILE [--version X.Y.Z]
  mkjmod.py info FILE [--json]

`build` takes the module's library from the Blackfin build (BUILD, default build/bfin-sim: modules/NAME/
libjim_engine_NAME.a, NAME being DIR's last part), links it into one relocatable object (bfin-elf-ld -r: its code, read-only
data, data and bss each one section), and writes the image and what the loader patches: every reference to the core
as an import by name, every absolute address inside the module as a relocation against the block's base. PC-relative
references inside the module are resolved here (the block is placed whole).

It refuses, with the reason:
  - an import that isn't in the core's export table (core/os/exports.def; SAFETY.md S5: nothing there reaches
    hardware);
  - an absolute address into the processor's registers (0xFFC00000 and up): a symbol there, or a pointer or index
    register loaded with one ("P0.H = 0xffc0");
  - a section or a relocation type it doesn't know;
  - a descriptor that isn't there, or disagrees with --descriptor (the manifest tool's facts) or the manifest;
  - a stack deeper than a module may have: its deepest callback with what it calls in the core, from the compiler's
    call graph and the image's frames (tools/check_stack.py's model), against JIM_MODFILE_STACKS for a privileged
    module (the core's stack) and its own user stack for an isolated one (E331; a warning near it).

Every build then checks itself: the same object linked by GNU ld at a test address, with every import at a made-up
address, must equal byte for byte what the loader's relocation (done here as the core does it) makes of the file.

`host`: the simulator's module file (ADR 0018): the same header, machine 1 (bytes 46-47), the host library LIB (the
module built for this computer: platform/sim's modules/NAME.so) as its image, id, name, kind, ABI and version from the
manifest (--version: another version of it, for the seed's tests). The simulator loads it with dlopen; the unit refuses
it.

`--lib LIB`: the module's Blackfin library when it isn't BUILD/modules/NAME's (the core's test modules, tests/modules:
their sources are DIR's).

`--image ELF`: the image the stack is measured against (default: the image without modules, jimos-os-empty.elf).

`--manifest`: the module's checked module.json (ADR 0016) for its version and bulk_min (default: DIR/module.json if
there is one); without one, the version is --version (default 0.0.0) and bulk_min is bulk_size.
"""
from __future__ import annotations

import json
import os
import re
import struct
import subprocess
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
# In the SDK (tools/jimos_sdk.py: this file in DIR/tools beside DIR/sdk.json, no JimOS source tree): the toolchain where
# sdk.json says, the export table and the stack table of the core's exports in DIR/lib.
SDK = json.loads((ROOT / "sdk.json").read_text()) if (ROOT / "sdk.json").exists() else None
BIN = ROOT / SDK["toolchain"] / "bin" if SDK else ROOT / ".cache" / "toolchain" / "bfin" / "bin"
EXPORTS = ROOT / "lib" / "exports.def" if SDK else ROOT / "core" / "os" / "exports.def"
STACKS = ROOT / "lib" / "stacks.json"  # the SDK's: each export's deepest stack in the image it was made from

MAGIC, VERSION, HEADER = 0x444F4D4A, 1, 128  # jim/modfile.h's JIM_MODFILE_VERSION: the one format
MACHINE_BLACKFIN, MACHINE_HOST = 0, 1  # bytes 46-47 (jim/modfile.h's JIM_MODFILE_MACHINE_*)
HOST_MAX = 4 << 20  # a host module file's bytes, at most (JIM_MODFILE_HOST_MAX)
ABS32, HI16, LO16, PCREL24 = 1, 2, 3, 4
BASE = 0xFFFF
MMR = 0xFFC00000
DESCRIPTOR_BYTES = 272  # sizeof(jim_module) on a 32-bit target (modfile.c asserts it)
# GNU binutils' R_BFIN_* numbers (include/elf/bfin.h)
R_BFIN_HUIMM16, R_BFIN_LUIMM16, R_BFIN_PCREL24, R_BFIN_PCREL24_JUMP_L, R_BFIN_BYTE4_DATA = 0x07, 0x06, 0x0A, 0x0D, 0x12
KINDS = {1: "synth", 2: "effect", 3: "input", 4: "multitrack", 5: "note", 6: "modulator", 7: "mixer", 8: "recorder",
         9: "clock", 10: "utility", 11: "drum", 12: "synth-expression", 13: "drum-expression",
         14: "master"}
SECTIONS = (".text", ".rodata", ".data", ".bss")
# ADR 0020, section 3: a type's settings in the requests word, each `key: (bit, the value that sets it)`. No type has
# one: a setting a type gains takes a bit here (bits 2-7 are free) and a key in TYPES.
SETTING_BITS: dict[str, tuple[int, bool]] = {}
PRIVILEGED = 0x1  # the requests word (offset 40), bit 0 (JIM_MODFILE_PRIVILEGED): ADR 0019, "privileged": true
# Every kind runs isolated (E285: the tape, the mixer and the recorder, on the tracks and album services; E288: the
# utilities). Every module should ship isolated; one that declares "privileged" is warned about.
# E254, bit 1 (JIM_MODFILE_DATA_APART): the loader may place the module's data and bss apart from its code and
# constants (an isolated module's, in its own memory: ADR 0019). What makes that sound: the data starts 32-aligned and
# at least DATA_GAP bytes after the constants' end, and every reference lands on its symbol's side of the data's
# start (link refuses one that doesn't), so the loader tells a reference's side by its offset alone.
DATA_APART = 0x2
DATA_GAP = 32
# ADR 0020: the capabilities a manifest may declare ("capabilities": [...]), each a bit of the requests word from bit 8
# (jim/modfile.h's JIM_MODFILE_CAP_*, in the same order): the services built so far. The rest of ADR 0020's catalogue
# comes as each service is built (its order of building, section 2).
CAPABILITIES = {"log": 0x100, "radio": 0x200, "power": 0x400, "time": 0x800, "input": 0x1000,
                "output": 0x2000, "transport": 0x4000, "screen": 0x8000, "system": 0x10000, "screen-set": 0x20000,
                "motion": 0x40000, "samples": 0x80000, "storage": 0x100000, "time-set": 0x200000,
                "tracks": 0x400000, "expression": 0x800000, "album": 0x1000000, "midi": 0x2000000,
                "sends": 0x4000000, "levels": 0x8000000, "usb-out": 0x10000000, "history": 0x20000000}
# Every capability a manifest declares is given (ADR 0020, section 1 as amended 2026-12-09; E276). These keep or change
# something on the unit, within the limits their services enforce (JIM_MODFILE_CAPS_CHANGING): the tools name them to
# the owner at install.
CHANGING = ("screen-set", "storage", "time-set")
PLANNED = ("output-set",)
# ---- what a module.json may hold, by type (ADR 0016; ADR 0020, section 3; the owner, 2026-12-09) ----
#
# The one table of it: tools/check_modules.py and mkjmod refuse a key the module's type doesn't have, `jimos module
# info` prints a type's settings with the defaults filled in, and docs/modules.md's "The manifest by type" is written
# from it (tools/check_modules.py --write-docs; jimos check checks the two agree).
COMMON_REQUIRED = {
    "schema": "1",
    "id": "reverse-DNS, lower case, stable for ever: `org.example.hum`",
    "version": "semver: `1.2.0`",
    "kind": "the module's type, one of the types below (one a module, never a list)",
    "abi": "the module ABI it is built for (1 until JimOS 1.0.0)",
    "name": "shown on screen, 1 to 12 characters",
    "description": "one line, at most 160 characters",
    "license": "an SPDX identifier: `MIT`",
    "authors": "a list of names, at least one",
}
COMMON_OPTIONAL = {
    "capabilities": "the services it uses (ADR 0020): a list of names; each is given, every other is null",
    "privileged": "`true`: it runs outside isolation (ADR 0019); leave it out unless it must",
    "privileged_reason": "why it must, shown at install",
    "bulk_min": "the least big memory it can run with, bytes (default: the descriptor's `bulk_size`)",
    "cpu": "its measured cost: an `average` and a `worst` block (ADR 0016, section 4)",
    "screen": "a PNG of its page, 320 x 160, in its folder: `screen.png`; shown where it is listed (a registry "
              "requires one to publish)",
}
# Per type: what it is; where the core puts it (its place and keys); `keys`: the settings only this type may set, each
# (default, what it means); the capabilities such a module typically declares; what the core calls on it.
TYPES = {
    "synth": dict(
        what="An instrument for the synth channel: it plays the notes it is sent.",
        place="The synth channel's source: synth mode's T1. Shift + T1: the engines, one chosen swapping the engine "
              "alone (the expression, effects and modulators kept); shift + 1-8: a sound, loaded whole, in the sound "
              "browser. The first in that list (by name) fills the place on a fresh start, until another is chosen.",
        keys={},
        capabilities=("expression", "input", "samples", "transport", "motion"),
        calls="`init`, `handle_event` (notes, parameters, taps, bend, stop), `process`; `draw` or the kit's blocks; "
              "`save`, `load`, `presets`."),
    "drum": dict(
        what="A drum instrument for the drum channel: the keyboard's 24 keys are its notes 36 to 59.",
        place="The drum channel's source: drum mode's T1. Shift + T1: the engines; shift + 1-8: a sound, in the "
              "sound browser. The first in that list (by name) fills the place on a fresh start.",
        keys={},
        capabilities=("expression", "input", "samples", "transport"),
        calls="As a synth."),
    "effect": dict(
        what="It transforms the sound given to it, in place.",
        place="A channel's or the master's effects rack (T3 in synth, drum and mixer mode; shift + T3: the effects "
              "list, where one is added, moved, removed). Every installed effect is offered in every effects list. "
              "Every rack starts empty.",
        keys={},
        capabilities=("transport", "log"),
        calls="`init`, `handle_event`, `process` (always, on silence too: a channel's effects run whether or not "
              "its source sounds); `draw` or the kit's blocks."),
    "input": dict(
        what="It gives the input channel its sound: one of the platform's inputs, passed through, or its own.",
        place="The input channel's source: the mic key (its page, monitoring on); shift + mic: the inputs to choose "
              "from. The first in that list (by name) fills the place on a fresh start.",
        keys={},
        capabilities=("input", "radio", "samples"),
        calls="`init` (it asks for its route), `handle_event`, `process`; `draw` or the kit's blocks."),
    "note": dict(
        what="A note effect: it takes the notes played and gives notes (a sequencer, an arpeggiator). No audio.",
        place="A channel's sequencer place: the sequencer key in synth and drum mode; shift + it: the sequencers to "
              "choose from. Empty until one is chosen (the key takes the first).",
        keys={},
        capabilities=("transport", "midi"),
        calls="`init`, `handle_event` (the notes played), `notes` (once a chunk); `draw` or the kit's blocks; "
              "`save`, `load`."),
    "modulator": dict(
        what="It gives an offset the core adds to one parameter of another module (an LFO; the value, moved by a level, "
             "the notes, the tilt or MIDI).",
        place="A channel's or the master's modulators (T4; shift + T4: the list). Its parameters 2 and 3 are the "
              "core's: the target and its parameter.",
        keys={},
        capabilities=("transport", "motion", "levels"),
        calls="`init`, `handle_event`, `modulate` (once a chunk); `draw` or the kit's blocks."),
    "multitrack": dict(
        what="The multitrack: it records what is heard and plays its tracks into the mix.",
        place="The tape key. Shift + tape: the multitracks to choose from. The first in that list (by name) fills the place on a fresh start.",
        keys={},
        capabilities=("transport", "tracks"),
        calls="`init`, `handle_event` (its keys), `process`; `draw`; `save`, `load`; its `settings`."),
    "mixer": dict(
        what="It mixes the multitrack's tracks and the live sound into the master.",
        place="Mixer mode's T1. Shift + T1: the mixers to choose from. The first in that list (by name) fills the place on a fresh start.",
        keys={},
        capabilities=("tracks",),
        calls="`init`, `handle_event`, `process`; `draw`; `save`, `load`."),
    "recorder": dict(
        what="It records the master after its effects (the album) and plays it back.",
        place="The COM key. Shift + COM: the recorders to choose from. The first in that list (by name) fills the place on a fresh start.",
        keys={},
        capabilities=("album", "transport"),
        calls="`init`, `handle_event`, `process`, `background`; `draw`."),
    "clock": dict(
        what="The tempo's page and the click: it asks the transport for the tempo.",
        place="The tempo key. Shift + tempo: the clock modules to choose from, and `none` (E336). The first "
              "installed fills the place until another is chosen.",
        keys={},
        capabilities=("transport",),
        calls="`init`, `handle_event`, `process` (the click); `draw` or the kit's blocks."),
    "utility": dict(
        what="A page about the unit itself, with no audio.",
        place="Settings (shift + help), utilities. Its page is a page like any module's: parameters with values the "
              "host keeps (or `endless` ones, turned by detents), taps, the keys it asks for, help built from what "
              "it declares. A blue click goes back to the list. One with its own `draw` has the whole screen, the "
              "bar's rows too; without one the core draws its parameters as the kit's blocks, and the bottom bar.",
        keys={},
        capabilities=("system", "screen", "screen-set", "power", "time", "time-set", "storage", "log"),
        calls="`init` each time it opens, `handle_event` (`JIM_EVENT_PARAM` for a parameter with a value, "
              "`JIM_EVENT_TURN` for an endless one, taps, keys, shown), `draw` or `show` and `visual`, `idle`, "
              "`animating`, all in the main loop; never `process`."),
    "synth-expression": dict(
        what="The page of the synth channel's expression: it shows the settings the core keeps (play mode, glide, "
             "velocity, the voice count and the rest), asks for changes through the expression service, and supplies "
             "the envelope's curve and the tuning (\"The envelope's curve\", below). No audio.",
        place="Synth mode's T2. Shift + T2: the expressions to choose from. The first in that list (by name) fills the place on a fresh start; "
              "with none the notes play with the settings as they are.",
        keys={},
        capabilities=("expression",),
        calls="`init`, `handle_event` (turns, taps, the keys it asks for, shown), `background` (where it asks for a "
              "curve), `draw` or the kit's blocks; never `process`."),
    "drum-expression": dict(
        what="The page of the drum channel's expression: the dynamic envelope over each hit.",
        place="Drum mode's T2. Shift + T2: the expressions to choose from. The first in that list (by name) fills the place on a fresh start.",
        keys={},
        capabilities=("expression",),
        calls="As a synth expression."),
    "master": dict(
        what="The master's own page and stage (E300, E332), open for whatever a module developer wants to do there "
             "(the owner, 2026-12-09): a page in mixer mode and, if it has a `process`, the first stage on the "
             "master's sound. None ships with JimOS.",
        place="Mixer mode's T2. Shift + T2: the installed master modules to choose from, and `none`. The first "
              "in that list (by name) fills the place on a fresh start; `none`, once chosen, is kept. With none "
              "installed T2 says so. In the "
              "signal path its `process` comes after the mixer and before the master's effects rack (T3), which the "
              "master's modulators (T4) move: channels and tape, the mixer, the master, the master's effects, then "
              "the recorder, the click (never recorded), the output.",
        keys={},
        capabilities=("output", "transport", "midi", "log"),
        calls="`init`, `handle_event` (turns, taps, the keys it asks for, shown), `draw` or the kit's blocks, "
              "`idle`; `save`, `load` (kept with the setup). `process` is optional: with one it is given the "
              "master's stereo sound and returns it in place, every block, on silence too; without one it is a page "
              "only and the audio path never calls it. It needs `init`, `handle_event`, and `draw` or a named first "
              "parameter. It may declare any capability, as any module; it runs isolated."),
}


def type_keys(kind: str) -> dict:
    """The settings a module of this type may set in its module.json: name -> (default, meaning)."""
    return TYPES.get(kind, {}).get("keys", {})


def type_settings(manifest: dict | None) -> dict:
    """Its type's settings with the defaults filled in."""
    manifest = manifest or {}
    return {k: manifest.get(k, d[0]) for k, d in type_keys(manifest.get("kind", "")).items()}


# What a descriptor must have, by type (ADR 0020, section 4; E324): the core's own rule (audio.c's refusal()), so a
# module the unit would refuse is refused at build. What a type doesn't need may be absent.
PAGE_KINDS = ("utility", "synth-expression", "drum-expression", "master")  # a page: process never or optional
NO_AUDIO = {"note": "notes", "modulator": "modulate"}  # no process(): their work is this callback, which they must have
# The function fields' offsets in the descriptor on a 32-bit target (jim/module.h; modfile.c asserts the size), and
# the parameters' names: 8 of jim_param_info (a name, a q15) from +40.
DESCRIPTOR_FIELDS = {"init": 196, "handle_event": 200, "process": 204, "draw": 208, "notes": 232, "modulate": 236}
PARAMS_AT, PARAM_BYTES = 40, 8


def descriptor_problems(kind: str, has: dict, params: list) -> list[str]:
    """Why the core would refuse a descriptor: `has` the function fields given (DESCRIPTOR_FIELDS' names -> bool),
    `params` the eight parameters' names (None: unused). A field absent from `has` isn't judged."""
    problems = []
    if not (has.get("init", True) and has.get("handle_event", True)):
        problems.append("a callback missing: every module needs init and handle_event")
    if kind in PAGE_KINDS:
        if kind != "utility" and not has.get("draw", True) and not params[0]:
            problems.append("a page needs draw or a named first parameter")
    elif kind in NO_AUDIO:
        if not has.get(NO_AUDIO[kind], True):
            problems.append(f"a {kind} module needs {NO_AUDIO[kind]} (it has no process: it is never called)")
    elif not has.get("process", True):
        problems.append(f"a {kind} needs process")
    for p, name in enumerate(params):
        if name is not None and not 0 < len(name) <= 12:
            problems.append(f"parameter {p}'s name {name!r} is empty or over 12 characters (JIM_NAME_MAX)")
        elif name == "-":
            problems.append(f'parameter {p} is named "-": leave an unused control unnamed (ADR 0020, section 4), '
                            'or the page shows a control called "-"')
    return problems


def type_problems(manifest: dict) -> list[str]:
    """What's wrong with the keys of a manifest: one no module has, one its type doesn't have, a setting that isn't
    true or false."""
    kind = manifest.get("kind")
    mine = type_keys(kind) if isinstance(kind, str) else {}
    known = list(COMMON_REQUIRED) + list(COMMON_OPTIONAL)
    has = ", ".join(mine) if mine else "no settings of its own"
    problems = []
    for key in manifest:
        if key in known or key == "computed":  # "computed": `jimos module build`'s own addition to the checked manifest
            continue
        owners = [t for t, d in TYPES.items() if key in d["keys"]]
        if key in mine:
            if not isinstance(manifest[key], bool):
                problems.append(f"'{key}' is {manifest[key]!r}: true or false (default {str(mine[key][0]).lower()})")
        elif owners:
            problems.append(f"'{key}' is a setting of the type {', '.join(owners)}, not of {kind!r} (a {kind} may "
                            f"set: {has})")
        else:
            problems.append(f"unknown field '{key}' (every module: {', '.join(known)}; a {kind}: {has})")
    return problems


def types_markdown() -> str:
    """docs/modules.md's "The manifest by type", from the tables above."""
    out = ["Every `module.json` has these keys:", "", "| Key | | What |", "|---|---|---|"]
    out += [f"| `{k}` | required | {v} |" for k, v in COMMON_REQUIRED.items()]
    out += [f"| `{k}` | optional | {v} |" for k, v in COMMON_OPTIONAL.items()]
    out += ["", "A key that isn't here or in the module's type below is refused, by `jimos module check` and by the",
            "build (`mkjmod`), with the keys the type has. `jimos module info` prints a type's settings with the",
            "defaults filled in."]
    for name, t in TYPES.items():
        out += ["", f"**`{name}`**", "", "| | |", "|---|---|", f"| What it is | {t['what']} |",
                f"| Its place and keys | {t['place']} |"]
        if t["keys"]:
            for k, (default, meaning) in t["keys"].items():
                out.append(f"| Setting `\"{k}\"` | `true` or `false`, default `{str(default).lower()}`: {meaning} |")
        else:
            out.append("| Settings of its own | none |")
        caps = ", ".join(f"`{c}`" for c in t["capabilities"]) or "none"
        out += [f"| Capabilities it typically declares | {caps} |", f"| What the core calls | {t['calls']} |"]
    return "\n".join(out) + "\n"


LINK_SCRIPT = """SECTIONS
{
    .text : { *(.text) *(.text.*) }
    .rodata : { *(.rodata) *(.rodata.*) }
    .data : { *(.data) *(.data.*) }
    .bss : { *(.bss) *(.bss.*) *(COMMON) }
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame) }
}
"""


class Refused(Exception):
    pass


# ---- a minimal ELF32 little-endian reader ----

class Elf:
    def __init__(self, data: bytes) -> None:
        if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
            raise Refused("not a 32-bit little-endian ELF object")
        self.data = data
        (self.type, self.machine, _, _, _, shoff, _, _, _, _, shentsize, shnum, shstrndx) = struct.unpack_from(
            "<HHIIIIIHHHHHH", data, 16)
        self.sections = []
        for i in range(shnum):
            name, typ, flags, addr, off, size, link, info, align, entsize = struct.unpack_from(
                "<IIIIIIIIII", data, shoff + i * shentsize)
            self.sections.append(dict(name=name, type=typ, flags=flags, addr=addr, off=off, size=size, link=link,
                                      info=info, align=align, entsize=entsize))
        names = self.sections[shstrndx]
        for s in self.sections:
            s["name"] = self.cstr(names["off"] + s["name"])
        self.symbols = []
        for s in self.sections:
            if s["type"] == 2:  # SHT_SYMTAB
                strtab = self.sections[s["link"]]
                for k in range(s["size"] // 16):
                    name, value, size, info, other, shndx = struct.unpack_from("<IIIBBH", data, s["off"] + 16 * k)
                    self.symbols.append(dict(name=self.cstr(strtab["off"] + name), value=value, size=size,
                                             bind=info >> 4, type=info & 15, shndx=shndx))

    def cstr(self, at: int) -> str:
        end = self.data.index(b"\0", at)
        return self.data[at:end].decode("latin-1")

    def section(self, name: str):
        for i, s in enumerate(self.sections):
            if s["name"] == name:
                return i, s
        return None, None

    def contents(self, s) -> bytes:
        return b"" if s["type"] == 8 else self.data[s["off"]:s["off"] + s["size"]]  # SHT_NOBITS

    def relas(self, target: int):
        for s in self.sections:
            if s["type"] == 4 and s["info"] == target:  # SHT_RELA
                for k in range(s["size"] // 12):
                    off, info, addend = struct.unpack_from("<IIi", self.data, s["off"] + 12 * k)
                    yield off, info & 0xFF, info >> 8, addend
            elif s["type"] == 9 and s["info"] == target:  # SHT_REL: GCC never writes them for the Blackfin
                raise Refused("REL relocations (only RELA are known)")


def tool(name: str) -> str:
    return str(BIN / f"bfin-elf-{name}")


def exports() -> set[str]:
    return set(re.findall(r"^JIM_EXPORT\((\w+)\)$", EXPORTS.read_text(), re.M))


def align(n: int, a: int) -> int:
    return (n + a - 1) // a * a


def relocatable(lib: Path, out: Path) -> Path:
    """The library linked into one relocatable object: its four sections."""
    out.parent.mkdir(parents=True, exist_ok=True)
    script = out.with_suffix(".ld")
    script.write_text(LINK_SCRIPT)
    done = subprocess.run([tool("ld"), "-r", "-d", "-T", str(script), "--whole-archive", str(lib), "-o", str(out)],
                          capture_output=True, text=True)
    if done.returncode:
        raise Refused(f"bfin-elf-ld -r failed: {done.stderr.strip()}")
    return out


def layout(elf: Elf) -> dict:
    """Where each section lands in the block: code at 0, then read-only data, data, bss, each at its alignment."""
    at, places = 0, {}
    for name in SECTIONS:
        i, s = elf.section(name)
        size, a = (s["size"], max(s["align"], 4)) if s else (0, 4)
        if a > 32:
            raise Refused(f"{name} is aligned to {a}: a module's block is aligned to 32")
        if name == ".data":  # E254: a gap, then the data 32-aligned (DATA_APART)
            at, a = at + DATA_GAP, 32
        at = align(at, a)
        places[name] = (i, at, size)
        at += size
    for s in elf.sections:
        if s["flags"] & 2 and s["name"] not in SECTIONS and s["size"]:  # SHF_ALLOC
            raise Refused(f"a section mkjmod doesn't know: {s['name']}")
    return places


def link(elf: Elf, places: dict, allowed: set[str]) -> tuple[bytearray, list, list[str], int]:
    """The image (code, rodata, data) with the module's own PC-relative references resolved; the relocations and
    imports for the loader; the bss's end (the block's size)."""
    image_end = places[".data"][1] + places[".data"][2]
    image = bytearray(image_end)
    base_of, writable = {}, set()
    data_at = places[".data"][1]
    for name in SECTIONS:
        i, at, size = places[name]
        if i is None:
            continue
        base_of[i] = at
        if name in (".data", ".bss"):
            writable.add(i)
        if name != ".bss":
            image[at:at + size] = elf.contents(elf.sections[i])
    imports, relocs = [], []
    for name in (".text", ".rodata", ".data"):
        i, at, _ = places[name]
        if i is None:
            continue
        for off, typ, symi, addend in elf.relas(i):
            sym = elf.symbols[symi]
            where = at + off
            if sym["shndx"] == 0:  # undefined: the core's
                target = sym["name"][1:] if sym["name"].startswith("_") else sym["name"]  # C's names, as GCC prefixes them
                if target not in allowed:
                    raise Refused(f"it imports {target}, which isn't in the core's export table (core/os/exports.def)")
                if target not in imports:
                    imports.append(target)
                s, against = 0, imports.index(target)
            elif sym["shndx"] == 0xFFF1:  # SHN_ABS
                if (sym["value"] + addend) & 0xFFFFFFFF >= MMR:
                    raise Refused(f"an absolute address into the processor's registers: {sym['name']}")
                raise Refused(f"an absolute symbol ({sym['name']}): a module's addresses are its own or the core's")
            elif sym["shndx"] in base_of:
                s, against = base_of[sym["shndx"]] + sym["value"], BASE
                if (sym["shndx"] in writable) != (s + addend >= data_at):  # E254: DATA_APART's rule
                    raise Refused(f"a reference to {sym['name']} {addend:+d} lands on the other side of its data's "
                                  "start: the loader couldn't place its data apart")
            else:
                raise Refused(f"a reference into a section mkjmod doesn't place ({sym['name']})")
            if typ in (R_BFIN_PCREL24, R_BFIN_PCREL24_JUMP_L):
                insn = where - 2  # the relocation points at the instruction's second half (binutils' elf32-bfin.c)
                if against == BASE:  # inside the module: resolved now
                    d = (s + addend - insn) & 0xFFFFFFFF
                    if d & 1 or (d & 0xFF000000) not in (0, 0xFF000000):
                        raise Refused("a call inside the module out of reach")
                    put_pcrel(image, insn, d)
                else:
                    relocs.append((insn, PCREL24, against, s + addend))
            elif typ == R_BFIN_HUIMM16:
                relocs.append((where, HI16, against, s + addend))
            elif typ == R_BFIN_LUIMM16:
                relocs.append((where, LO16, against, s + addend))
            elif typ == R_BFIN_BYTE4_DATA:
                relocs.append((where, ABS32, against, s + addend))
            else:
                raise Refused(f"a relocation type mkjmod doesn't know: 0x{typ:02x} against {sym['name']}")
    bss_i, bss_at, bss_size = places[".bss"]
    return image, sorted(relocs), imports, max(align(bss_at + bss_size, 4), image_end)


def put_pcrel(image: bytearray, insn: int, d: int) -> None:
    first = struct.unpack_from("<H", image, insn)[0]
    struct.pack_into("<HH", image, insn, (first & 0xFF00) | ((d >> 17) & 0xFF), (d >> 1) & 0xFFFF)


def apply(image: bytearray, relocs: list, base: int, addresses: list[int]) -> bytearray:
    """The loader's patching (core/os/src/modfile.c's jim_modfile_link), for the self-check."""
    out = bytearray(image)
    for where, typ, against, addend in relocs:
        value = ((base if against == BASE else addresses[against]) + addend) & 0xFFFFFFFF
        if typ == ABS32:
            struct.pack_into("<I", out, where, value)
        elif typ == HI16:
            struct.pack_into("<H", out, where, value >> 16)
        elif typ == LO16:
            struct.pack_into("<H", out, where, value & 0xFFFF)
        else:
            put_pcrel(out, where, (value - (base + where)) & 0xFFFFFFFF)
    return out


def self_check(obj: Path, places: dict, image: bytearray, relocs: list, imports: list[str]) -> None:
    """GNU ld links the same object at a test address; it must equal the loader's result there, byte for byte."""
    base = 0x00200000
    fake = [0x00300000 + 0x40 * k for k in range(len(imports))]
    script = obj.with_name(obj.stem + "-check.ld")
    lines = ["SECTIONS {"]
    for name in SECTIONS:
        i, at, _ = places[name]
        if i is not None:
            lines.append(f"  {name} 0x{base + at:x} : {{ *({name}) }}")
    lines.append("}")
    script.write_text("\n".join(lines) + "\n")
    out = obj.with_name(obj.stem + "-check.elf")
    syms = []
    for name, addr in zip(imports, fake):
        syms += ["--defsym", f"_{name}=0x{addr:x}"]
    done = subprocess.run([tool("ld"), "-T", str(script), "-e", "0", "--no-warn-rwx-segments", *syms, str(obj),
                           "-o", str(out)], capture_output=True, text=True)
    if done.returncode:
        raise Refused(f"the self-check's link failed: {done.stderr.strip()}")
    ref = Elf(out.read_bytes())
    want = apply(image, relocs, base, fake)
    for name in (".text", ".rodata", ".data"):
        i, at, size = places[name]
        if i is None or not size:
            continue
        _, s = ref.section(name)
        got = ref.contents(s)
        if bytes(want[at:at + size]) != got:
            k = next(n for n in range(size) if want[at + n] != got[n])
            raise Refused(f"mkjmod's relocation differs from GNU ld's in {name} at 0x{k:x}: a bug in mkjmod")


# ---- the code's check (E250; ADR 0019: a first line in front of isolation, never the protection by itself) ----
#
# The same check as the loader's (core/os/src/modfile.c, jim_modfile_scan: keep the two alike; tools/test_modcheck.py runs both over the
# same bad files). The opcodes are the manual's: Blackfin Processor Programming Reference rev 2.2 (PRM), Appendix C.
# - An instruction is 16 bits when its first word is below 0xC000, else 32 (every 32-bit opcode of Appendix C, listed by
#   code from p. C-141, begins 0xC000 or above; C-11: the length is in the first word); 0xC800-0xCFFF opens a parallel
#   issue, two 16-bit instructions after it (C-102's MNOP, C-104's note: "add 0x0800 0000"). mkjmod checks the rule
#   against the disassembler's boundaries at every build (boundaries_check).
# - Refused, each with its name and place:
#     RTI, RTX, RTN, RTE (0x0011-0x0014, Table C-9, p. C-14): protected (Table 3-3, p. 3-4)
#     IDLE, CSYNC, SSYNC, EMUEXCPT, ABORT (0x0020, 0x0023-0x0025, 0x002F), CLI, STI (0x0030-0x0037, 0x0040-0x0047),
#     RAISE, EXCPT (0x0090-0x00AF), TESTSET (0x00B0-0x00B7): Table C-18, pp. C-101, C-102. CLI, STI, RAISE and IDLE are
#       protected; a module returns by RTS and never raises an exception on purpose (the call's way back is the core's
#       own EXCPT, isolate_entry.S); the rest a module has no use for (it writes no register that needs a sync)
#     FLUSH, FLUSHINV, IFLUSH, with [Preg] or [Preg++] (0x0248-0x025F, 0x0268-0x027F, Table C-19, p. C-103): the caches
#       are the core's; IFLUSH at a loop's end stalls the processor for ever (anomaly 05000443)
#     a move, push or pop of USP, SEQSTAT, SYSCFG, RETI, RETX, RETN, RETE or EMUDAT (register group 7, Table C-4,
#       p. C-8; moves 0x3000-0x3FFF, Table C-11, p. C-29; push and pop 0x0100-0x017F, Table C-12, p. C-38): none is
#       accessible in user mode (Table 3-2, p. 3-4)
#     a pointer, index or base register's high half loaded with 0xFFC0 or more (reg_hi = uimm16, 0xE140-0xE15F, Table
#       C-10, p. C-16): an address in the processor's registers (p. 3-4)
#     a jump, call or loop (0x1000-0x2FFF, 0xE200-0xE3FF, 0xE080-0xE0FF, Table C-9, pp. C-13 to C-15) to anywhere but
#       the start of an instruction of the module's own, or a call of a core function by the loader's relocation
#     a relocation that patches anything but the instruction or the data its kind is for, or names an address outside
#       the module and the export it is against
FORBIDDEN_16 = (  # (mask, value, what)
    (0xFFFF, 0x0011, "RTI"), (0xFFFF, 0x0012, "RTX"), (0xFFFF, 0x0013, "RTN"), (0xFFFF, 0x0014, "RTE"),
    (0xFFFF, 0x0020, "IDLE"), (0xFFFF, 0x0023, "CSYNC"), (0xFFFF, 0x0024, "SSYNC"), (0xFFFF, 0x0025, "EMUEXCPT"),
    (0xFFFF, 0x002F, "ABORT"), (0xFFF8, 0x0030, "CLI"), (0xFFF8, 0x0040, "STI"), (0xFFF0, 0x0090, "RAISE"),
    (0xFFF0, 0x00A0, "EXCPT"), (0xFFF8, 0x00B0, "TESTSET"), (0xFFD8, 0x0248, "FLUSHINV"), (0xFFD8, 0x0250, "FLUSH"),
    (0xFFD8, 0x0258, "IFLUSH"),
)
IMPORT_ADDEND_MAX = 0x10000  # a data export's field: at most this far into it (JIM_MODCHECK_IMPORT_ADDEND)


def forbidden(w0: int, w1: int, relocated: bool) -> str | None:
    """What a module may not have in the instruction beginning w0 (w1: a 32-bit one's second word), or None."""
    if w0 < 0xC000:
        for mask, value, what in FORBIDDEN_16:
            if w0 & mask == value:
                return what
        if w0 & 0xFF80 == 0x0100 and (w0 >> 3) & 7 == 7:
            return "a push or pop of a system register"
        if w0 & 0xF000 == 0x3000 and ((w0 >> 9) & 7 == 7 or (w0 >> 6) & 7 == 7):
            return "a move of a system register"
        return None
    if w0 & 0xFFE0 == 0xE140 and not relocated and w1 >= MMR >> 16:
        group, reg = (w0 >> 3) & 3, w0 & 7
        if group == 1 or (group >= 2 and reg < 4):  # P0-P5, SP, FP; I0-I3; B0-B3
            return "an address in the processor's registers"
    return None


def sext(v: int, bits: int) -> int:
    return v - (1 << bits) if v & (1 << (bits - 1)) else v


def branch_targets(pc: int, w0: int, w1: int) -> list[int]:
    """Where a PC-relative jump, call or loop set-up at pc goes (PRM Table C-9)."""
    if w0 & 0xF000 == 0x1000:  # IF CC JUMP pcrel11m2
        return [pc + 2 * sext(w0 & 0x3FF, 10)]
    if w0 & 0xF000 == 0x2000:  # JUMP.S pcrel13m2
        return [pc + 2 * sext(w0 & 0xFFF, 12)]
    if w0 & 0xFE00 == 0xE200:  # JUMP.L, CALL pcrel25m2
        return [pc + 2 * sext((w0 & 0xFF) << 16 | w1, 24)]
    if w0 & 0xFF80 == 0xE080:  # LSETUP (pcrel5m2, pcrel11m2)
        return [pc + 2 * (w0 & 0xF), pc + 2 * (w1 & 0x3FF)]
    return []


def scan_code(image: bytes, code_bytes: int, rodata_at: int, block_bytes: int, relocs: list) -> list[int]:
    """The check of a module's code and relocations (above): raises Refused with the reason and the place; returns the
    instructions' offsets. `relocs`: (where, type, against, addend), sorted."""
    def refuse(what: str, at: int):
        raise Refused(f"its code: {what} at +0x{at:x}")

    if code_bytes & 1 or code_bytes > len(image) or not code_bytes <= rodata_at <= len(image) <= block_bytes:
        raise Refused("its sections don't fit together")
    by_where = {}
    last_end = 0
    for where, typ, against, addend in relocs:
        width = 4 if typ in (ABS32, PCREL24) else 2
        if where < last_end or where & 1 or where + width > len(image):
            refuse("a relocation out of order or out of the file", where)
        last_end = where + width
        if typ == PCREL24:
            if against == BASE or addend != 0:
                refuse("a call's relocation that isn't a core function's", where)
        elif against == BASE:
            if not 0 <= addend <= block_bytes:
                refuse("a relocation to an address outside the module", where)
        elif not 0 <= addend < IMPORT_ADDEND_MAX:
            refuse("a relocation far outside the export it names", where)
        if typ == ABS32:
            if where < rodata_at or where & 3:
                refuse("a data relocation in the code", where)
        elif where >= code_bytes:
            refuse("a code relocation in the data", where)
        by_where[where] = typ
    starts, branches = [], []
    pc, parallel = 0, 0
    while pc < code_bytes:
        w0 = struct.unpack_from("<H", image, pc)[0]
        n = 2 if w0 < 0xC000 else 4
        if n == 4 and pc + 4 > code_bytes:
            refuse("an instruction cut short", pc)
        if parallel and n != 2:
            refuse("a parallel instruction's part that isn't 16 bits", pc)
        w1 = struct.unpack_from("<H", image, pc + 2)[0] if n == 4 else 0
        here = by_where.get(pc) if n == 4 else None
        imm = by_where.get(pc + 2) if n == 4 else None
        if n == 2 and pc in by_where:
            refuse("a relocation that isn't on an instruction's field", pc)
        if here is not None and not (here == PCREL24 and w0 & 0xFE00 == 0xE200):
            refuse("a relocation that isn't on a call or a jump", pc)
        if imm is not None and not ((imm == HI16 and w0 & 0xFFE0 == 0xE140) or (imm == LO16 and w0 & 0xFFE0 == 0xE100)):
            refuse("a relocation that isn't on a register's half", pc)
        what = forbidden(w0, w1, imm is not None)
        if what:
            refuse(what, pc)
        if not parallel:
            starts.append(pc)
        if here is None:
            branches += [(pc, t) for t in branch_targets(pc, w0, w1)]
        parallel = 2 if n == 4 and w0 & 0xF800 == 0xC800 else max(parallel - 1, 0)
        pc += n
    if parallel:
        refuse("a parallel instruction cut short", code_bytes)
    marks = set(starts)
    for at, target in branches:
        if target not in marks:
            refuse("a jump, call or loop to outside its code or into an instruction", at)
    return starts


def boundaries_check(obj: Path, starts: list[int]) -> None:
    """mkjmod's instruction boundaries (scan_code's length rule) against the disassembler's, over the module's code."""
    dis = subprocess.run([tool("objdump"), "-d", "-z", "-j", ".text", str(obj)], capture_output=True, text=True,
                         check=True).stdout
    theirs = []
    for line in dis.splitlines():
        m = re.match(r"\s*([0-9a-f]+):\t(?:[0-9a-f]{2} )+\s*\t\S", line)  # a continuation line has no instruction
        if m:
            theirs.append(int(m.group(1), 16))
    if theirs != starts:
        k = next((a for a, b in zip(starts, theirs) if a != b), min(len(starts), len(theirs)))
        raise Refused(f"mkjmod's instruction boundaries differ from the disassembler's near +0x{k:x}: a bug in mkjmod, "
                      f"or data in the code")


def descriptor_symbol(elf: Elf, places: dict) -> tuple[str, int]:
    found = []
    for sym in elf.symbols:
        if sym["bind"] == 1 and sym["type"] == 1 and sym["shndx"] not in (0, 0xFFF1) and sym["size"] == DESCRIPTOR_BYTES:
            sec = elf.sections[sym["shndx"]]["name"]
            if sec in (".rodata", ".data"):
                found.append((sym["name"][1:], places[sec][1] + sym["value"]))
    if len(found) != 1:
        raise Refused(f"one module descriptor (a global const jim_module) expected, found {len(found)}"
                      + (f": {', '.join(n for n, _ in found)}" if found else ""))
    return found[0]


def cstring(image: bytes, relocs: list, at: int) -> str:
    """The string a pointer field at `at` in the image points to (a relocation against the block)."""
    for where, typ, against, addend in relocs:
        if where == at and typ == ABS32 and against == BASE:
            end = image.index(b"\0", addend)
            return image[addend:end].decode("utf-8")
    raise Refused(f"the descriptor's string at +{at} isn't the module's own")


def stack_depth(build: Path, lib: Path, obj: Path, fields: dict, image_elf: Path | None = None,
                src_dir: Path | None = None) -> dict:
    """field -> the stack its callback takes with what it calls (tools/check_stack.py's model), against the image
    without modules (jimos-os-empty: the same core as jimos-os, which carries the module files and so is built after
    them)."""
    cs = check_stack()
    g = cs.Graph()
    elf = image_elf or build / "platform" / "op1" / "jimos-os-empty.elf"
    if not elf.exists():
        raise Refused(f"no image to measure the stack against: {elf}")
    for o in cs.ninja_objects(str(build), os.path.relpath(elf, build)):
        ci = o[:-4] + ".ci"
        if os.path.exists(ci):
            g.read(ci)
    ours = []
    for o in lib_objects(build, lib):
        ci = o[:-4] + ".ci"
        if not os.path.exists(ci):
            raise Refused(f"no call graph for {o} (built without -fcallgraph-info=su?)")
        g.read(ci)
        ours.append(ci)
    listed = json.load(open(ROOT / "tools" / "stack_calls.json"))
    by_field = cs.descriptors(g, cs.module_fields())
    image = cs.Image([str(elf), str(obj)])
    walk = cs.Walk(g, by_field, listed.get("calls", {}), listed.get("assembly", {}), image,
                   listed.get("recursion", {}))
    # what tools/stack_calls.json says the core never reaches (bricks' render_on_stack: the core always gives
    # audio_scratch), as the image's check counts it
    walk.unreached = {cs.title_for(k, g) for k in listed.get("unreached", {})}
    sources = {os.path.realpath(str(c)) for c in (src_dir or ROOT / "modules" / lib.parent.name).glob("*.c")}
    depth = {}
    for field, fn in fields.items():
        title = next((t for t in g.frames if ":" in t and t.rsplit(":", 1) == [t.rsplit(":", 1)[0], fn]
                      and t.rsplit(":", 1)[0] in sources), fn)
        depth[field] = walk.deepest(title)[0]
    if walk.problems:
        raise Refused("its stack can't be counted: " + "; ".join(dict.fromkeys(walk.problems)))
    return depth


def stack_depth_sdk(objects: list[str], obj: Path, fields: dict, src_dir: Path) -> dict:
    """field -> the stack its callback takes, in the SDK: the module's own call graph (its objects' .ci files) and frames
    (its object's prologues), each call into the core counted as the deepest that export takes (lib/stacks.json, made
    from the image's own graph by tools/jimos_sdk.py, as stack_depth counts it in a JimOS tree). A call through a
    pointer: one its config gives (post, the log's write, the sample library's), by the pointer's name, as the deepest
    the core's takes; or one the module lists in its folder's stack_calls.json ("calls": {"FILE.c NAME": [targets]},
    a target "FILE.c:FUNCTION" or an export; "unreached": ["FILE.c:FUNCTION"]; "recursion": {"FILE.c:FUNCTION": N}, as
    JimOS's own tools/stack_calls.json)."""
    cs = check_stack()
    table = json.loads(STACKS.read_text())
    local_path = src_dir / "stack_calls.json"
    local = json.loads(local_path.read_text()) if local_path.exists() else {}

    def title(t: str) -> str:
        if ":" in t:
            f, fn = t.rsplit(":", 1)
            return os.path.realpath(src_dir / f) + ":" + fn
        return t

    g = cs.Graph()
    for o in objects:
        ci = str(Path(o).with_suffix(".ci"))
        if not os.path.exists(ci):
            raise Refused(f"no call graph for {o} (compiled without -fcallgraph-info=su?)")
        g.read(ci)
    leaves = dict(table["exports"])  # a core function: a leaf as deep as its deepest
    for name, depth in table["services"].items():
        leaves[f"(the core's {name})"] = depth
    calls = {k: [title(t) for t in v] for k, v in local.get("calls", {}).items()}

    class Walk(cs.Walk):
        def pointer_targets(self, at):
            f, text = self.source_line(at)
            mine = os.path.relpath(f, src_dir.resolve()) if os.path.realpath(f).startswith(
                os.path.realpath(src_dir)) else None
            targets = []
            for name in cs.CALLED.findall(text):
                if mine and f"{mine} {name}" in calls:
                    targets += calls[f"{mine} {name}"]
                elif name in table["services"]:
                    targets.append(f"(the core's {name})")
            if not targets:
                self.problems.append(f"a call through a pointer neither the core's (post, write, ...) nor listed in "
                                     f"its stack_calls.json: {f}:{at.rsplit(':', 2)[1]}: {text.strip()}")
            return targets

    walk = Walk(g, {f: set() for f in cs.module_fields()}, {}, leaves, cs.Image([str(obj)]),
                {title(k): v for k, v in local.get("recursion", {}).items()})
    walk.unreached = {title(t) for t in local.get("unreached", [])}
    sources = {os.path.realpath(str(c)) for c in src_dir.glob("*.c")}
    depth = {}
    for field, fn in fields.items():
        t = next((t for t in g.frames if ":" in t and t.rsplit(":", 1)[1] == fn and t.rsplit(":", 1)[0] in sources), fn)
        depth[field] = walk.deepest(t)[0]
    if walk.problems:
        raise Refused("its stack can't be counted: " + "; ".join(dict.fromkeys(walk.problems)))
    return depth


def check_stack():
    import importlib.util
    spec = importlib.util.spec_from_file_location("check_stack", ROOT / "tools" / "check_stack.py")
    cs = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(cs)
    return cs


def lib_objects(build: Path, lib: Path) -> list[str]:
    rel = os.path.relpath(lib, build)
    out = subprocess.run(["ninja", "-C", str(build), "-t", "commands", rel], capture_output=True, text=True)
    if out.returncode or not out.stdout.strip():
        raise Refused(f"ninja doesn't know {rel}")
    return [os.path.join(build, w) for w in out.stdout.strip().splitlines()[-1].split() if w.endswith(".obj")]


def callbacks(src_dir: Path, descriptor: str) -> dict:
    """field -> function, from the descriptor's initialiser in the module's sources."""
    for c in sorted(src_dir.glob("*.c")):
        text = c.read_text(encoding="utf-8", errors="replace")
        m = re.search(r"const jim_module " + re.escape(descriptor) + r" = \{(.*?)\n\};", text, re.S)
        if m:
            fields = re.findall(r"\.([a-z_]+)\s*=\s*([A-Za-z_]\w*)\s*,", m.group(1))
            known = check_stack().module_file_stacks()  # the function fields: not `.bulk_size = BULK_BYTES` (a macro)
            return {f: fn for f, fn in fields if f in known and re.search(r"\b" + re.escape(fn) + r"\s*\(", text)}
    raise Refused(f"no descriptor {descriptor} in {src_dir}")


def capability_problems(manifest: dict) -> list[str]:
    """What's wrong with a manifest's "capabilities" (ADR 0020): a list of known names, each once."""
    caps = manifest.get("capabilities", [])
    if not isinstance(caps, list) or not all(isinstance(c, str) for c in caps):
        return [f"capabilities {caps!r} must be a list of names (ADR 0020: {', '.join(CAPABILITIES)})"]
    problems = []
    for c in caps:
        if c in PLANNED:
            problems.append(f"capability {c!r} isn't a service yet (ADR 0020, section 2): built so far: "
                            f"{', '.join(CAPABILITIES)}")
        elif c not in CAPABILITIES:
            problems.append(f"capability {c!r} is unknown (ADR 0020: {', '.join(CAPABILITIES)})")
    if len(set(caps)) != len(caps):
        problems.append("capabilities lists a name twice")
    return problems


def requests_word(manifest: dict | None) -> int:
    """The header's requests (offset 40): privileged or not (ADR 0019), the capabilities declared (ADR 0020)."""
    manifest = manifest or {}
    problems = capability_problems(manifest) + (type_problems(manifest) if "kind" in manifest else [])
    if problems:
        raise Refused("; ".join(problems))
    word = PRIVILEGED if manifest.get("privileged") is True else 0
    for key, value in type_settings(manifest).items():  # its type's settings (none today: SETTING_BITS)
        bit, sets = SETTING_BITS[key]
        if value is sets:
            word |= bit
    for c in manifest.get("capabilities", []):
        word |= CAPABILITIES[c]
    return word


def settings_of(kind: str, word: int) -> dict:
    """A file's type settings, from its requests word (the defaults where the type has the key)."""
    return {key: bool(word & SETTING_BITS[key][0]) == SETTING_BITS[key][1] for key in type_keys(kind)}


def capabilities_of(word: int) -> list[str]:
    return [name for name, bit in CAPABILITIES.items() if word & bit]


def changing_of(capabilities: list[str]) -> list[str]:
    """Those of a file's capabilities that keep or change something on the unit (storage, screen-set)."""
    return [c for c in capabilities if c in CHANGING]


def privileged_warning(manifest: dict | None, kind: str) -> str | None:
    """A module that declares privileges its kind doesn't need: a warning, never a refusal (the owner,
    2026-12-09: as a container's privileged mode, highly advised against when not needed)."""
    if (manifest or {}).get("privileged") is True:
        return (f'"privileged": true, but its kind ({kind}) can run isolated: leave it out unless you must '
                "(privileged, a fault in the module restarts the unit instead of stopping the module, and nothing "
                "fences it: docs/modules.md)")
    return None


def version_number(text: str) -> int:
    m = re.fullmatch(r"(\d+)\.(\d+)\.(\d+)", text)
    if not m or any(int(x) > 255 for x in m.groups()):
        raise Refused(f"a version is MAJOR.MINOR.PATCH, each 0-255: {text}")
    return int(m[1]) << 16 | int(m[2]) << 8 | int(m[3])


def build_host(lib: Path, out: Path, manifest: dict) -> dict:
    """The simulator's module file: the header with machine 1 and the host library as its image (ADR 0018)."""
    image = lib.read_bytes()
    kinds = {v: k for k, v in KINDS.items()}
    if manifest.get("kind") not in kinds:
        raise Refused(f"the manifest's kind {manifest.get('kind')!r} isn't one this format knows")
    strings = manifest["id"].encode() + b"\0" + manifest["name"].encode() + b"\0"
    strings_at = HEADER
    image_at = align(strings_at + len(strings), 32)
    size = image_at + len(image)
    if size > HOST_MAX:
        raise Refused(f"{size} bytes: more than a host module file may have ({HOST_MAX})")
    blob = bytearray(size)
    blob[strings_at:strings_at + len(strings)] = strings
    blob[image_at:] = image
    kind = kinds[manifest["kind"]]
    struct.pack_into("<IHHII", blob, 0, MAGIC, VERSION, HEADER, size, 0)
    # the requests: ADR 0019, privileged or not; ADR 0020's capabilities
    struct.pack_into("<IIIIIIIHHI", blob, 16, int(manifest.get("abi", 0)), kind, 0, 0, 0, 0, requests_word(manifest), 0,
                     MACHINE_HOST, version_number(manifest.get("version", "0.0.0")))
    struct.pack_into("<IIIII", blob, 52, image_at, len(image), len(image), 1, 0)
    struct.pack_into("<IIIIII", blob, 72, 0, 0, 0, 0, strings_at, len(strings))
    struct.pack_into("<II", blob, 96, 0, len(manifest["id"]) + 1)
    if privileged_warning(manifest, manifest["kind"]):
        print(f"mkjmod: warning: {manifest['id']}: {privileged_warning(manifest, manifest['kind'])}", file=sys.stderr)
    struct.pack_into("<I", blob, 12, zlib.crc32(bytes(blob[16:])))
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(bytes(blob))
    return dict(id=manifest["id"], version=manifest.get("version", "0.0.0"), bytes=size, kind=manifest["kind"])


def build_jmod(src_dir: Path, out: Path | None, build: Path, manifest: dict | None, facts: dict | None,
               version: str, image_elf: Path | None = None, objects: list[str] | None = None,
               checked: bool = True, lib_path: Path | None = None) -> tuple[Path, dict]:
    """`objects`: the module's Blackfin objects, compiled by the SDK (tools/jimos_module_sdk.py) with their .ci files
    beside them; without, the library a JimOS tree's build made (BUILD/modules/NAME). `checked` False: the code's check
    left out (tools/test_modcheck.py's deliberately bad files, for the loader's check to refuse)."""
    name = src_dir.name
    if objects is not None:
        work = build / "jmod"
        work.mkdir(parents=True, exist_ok=True)
        lib = work / f"libjim_engine_{name}.a"
        lib.unlink(missing_ok=True)
        done = subprocess.run([tool("ar"), "rcs", str(lib), *objects], capture_output=True, text=True)
        if done.returncode:
            raise Refused(f"bfin-elf-ar failed: {done.stderr.strip()}")
    else:
        lib = lib_path or build / "modules" / name / f"libjim_engine_{name}.a"
        if lib_path:
            name = lib_path.stem
        if not lib.exists():
            raise Refused(f"no Blackfin build of {name}: {lib} (cmake --build --preset bfin-sim)")
        work = build / "jmod" / name
    obj = relocatable(lib, work / f"{name}.o")
    elf = Elf(obj.read_bytes())
    places = layout(elf)
    image, relocs, imports, block = link(elf, places, exports())
    if checked:  # E250: the loader's own check of the code and the relocations, and its length rule against objdump's
        boundaries_check(obj, scan_code(image, places[".text"][2], places[".rodata"][1], block, relocs))
    self_check(obj, places, image, relocs, imports)
    dname, dat = descriptor_symbol(elf, places)
    abi, kind, _, _, state_size, state_align, bulk_size = struct.unpack_from("<7I", image, dat)
    state_version = struct.unpack_from("<H", image, dat + 158)[0]
    mid, mname = cstring(image, relocs, dat + 8), cstring(image, relocs, dat + 12)
    if kind not in KINDS:
        raise Refused(f"kind {kind} isn't one this format knows")
    pointers = {where for where, _, _, _ in relocs}  # a pointer field is given iff it is relocated
    wrong = descriptor_problems(
        KINDS[kind], {f: dat + at in pointers for f, at in DESCRIPTOR_FIELDS.items()},
        [cstring(image, relocs, dat + PARAMS_AT + PARAM_BYTES * p)
         if dat + PARAMS_AT + PARAM_BYTES * p in pointers else None for p in range(8)])
    if wrong:
        raise Refused(f"the core would refuse its descriptor: {'; '.join(wrong)} (docs/modules.md, "
                      "\"What a descriptor must have\")")
    have = dict(id=mid, name=mname, abi=abi, kind=KINDS[kind], state_size=state_size, state_align=state_align,
                bulk_size=bulk_size, state_version=state_version)
    # The --descriptor facts come from the host build (tools/module_info), where a pointer is 8 bytes: a state holding
    # one is bigger there, and its alignment may differ. Only what doesn't depend on the machine is compared with it.
    machine_bound = {"state_size", "state_align"}
    for source, said in (("--descriptor", facts or {}), ("the manifest", manifest or {})):
        for key, value in said.items():
            if source == "--descriptor" and key in machine_bound:
                continue
            if key in have and have[key] != value and not (key == "kind" and value == kind):
                raise Refused(f"{source} says {key} {value!r}, the compiled descriptor {have[key]!r}")
    if manifest and "version" in manifest:
        version = manifest["version"]
    bulk_min = int((manifest or {}).get("bulk_min", bulk_size))
    if objects is not None:
        depth = stack_depth_sdk(objects, obj, callbacks(src_dir, dname), src_dir)
    else:
        depth = stack_depth(build, lib, obj, callbacks(src_dir, dname), image_elf, src_dir if lib_path else None)
    limits = check_stack().module_file_stacks()
    if (manifest or {}).get("privileged") is True:  # it runs on the core's stack: JIM_MODFILE_STACKS
        for field, need in depth.items():
            if need > limits.get(field, 0):
                raise Refused(f"its {field} needs {need} bytes of stack with what it calls, more than a privileged "
                              f"module's may have ({limits.get(field, 0)}: jim/modfile.h's JIM_MODFILE_STACKS)")
    else:  # E331: isolated, on its own user stack, whose end is a fault: that stack is the only limit
        own = check_stack().isolated_module_stacks()
        for field, need in depth.items():
            where = "the audio path's" if own[field] < 4096 else "the main loop's"
            if need > own[field]:
                raise Refused(f"its {field} needs {need} bytes of stack with what it calls, more than {where} "
                              f"isolated stack ({own[field]}: jim/modfile.h, E331)")
            if need > own[field] * 7 // 8:
                print(f"mkjmod: warning: {mid}: its {field} needs {need} bytes of stack, near {where} isolated "
                      f"stack ({own[field]}): running past it stops the module", file=sys.stderr)
    stacks = [min(depth.get(f, 0), 0xFFFF) for f in limits]  # a count over 65535 (the main loop's) is said as 65535
    strings = bytearray()

    def add(s: str) -> int:
        at = len(strings)
        strings.extend(s.encode() + b"\0")
        return at

    id_at, name_at = add(mid), add(mname)
    import_at = [add(n) for n in imports]
    image_at = HEADER
    relocs_at = align(image_at + len(image), 4)
    imports_at = relocs_at + 12 * len(relocs)
    strings_at = imports_at + 4 * len(imports)
    stacks_at = align(strings_at + len(strings), 2)
    size = stacks_at + 2 * len(stacks)
    blob = bytearray(size)
    blob[image_at:image_at + len(image)] = image
    for k, (where, typ, against, addend) in enumerate(relocs):
        struct.pack_into("<IBBHi", blob, relocs_at + 12 * k, where, typ, 0, against,
                         addend - (1 << 32) if addend >= 1 << 31 else addend)
    for k, at in enumerate(import_at):
        struct.pack_into("<I", blob, imports_at + 4 * k, at)
    blob[strings_at:strings_at + len(strings)] = strings
    struct.pack_into(f"<{len(stacks)}H", blob, stacks_at, *stacks)
    struct.pack_into("<IHHII", blob, 0, MAGIC, VERSION, HEADER, size, 0)
    requests = requests_word(manifest)  # ADR 0019: privileged or not; ADR 0020: capabilities
    if privileged_warning(manifest, KINDS.get(kind, "")):
        print(f"mkjmod: warning: {mid}: {privileged_warning(manifest, KINDS.get(kind, ''))}", file=sys.stderr)
    requests |= DATA_APART  # E254: laid out and checked for it (layout, link)
    struct.pack_into("<IIIIIIIHHI", blob, 16, abi, kind, state_size, state_align, bulk_size, bulk_min, requests,
                     state_version, MACHINE_BLACKFIN, version_number(version))
    struct.pack_into("<IIIII", blob, 52, image_at, len(image), block, 32, dat)
    struct.pack_into("<IIIIII", blob, 72, relocs_at, len(relocs), imports_at, len(imports), strings_at, len(strings))
    struct.pack_into("<II", blob, 96, id_at, name_at)
    struct.pack_into("<IIII", blob, 104, places[".text"][2], places[".rodata"][1], places[".data"][1],
                     places[".bss"][1])
    struct.pack_into("<I", blob, 120, stacks_at)
    struct.pack_into("<I", blob, 12, zlib.crc32(bytes(blob[16:])))
    out = out or ROOT / "build" / "modules" / f"{mid}-{version}.jmod"
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(bytes(blob))
    info = dict(have, version=version, bulk_min=bulk_min, stack=depth, bytes=size, code=places[".text"][2],
                rodata=places[".rodata"][2], data=places[".data"][2], bss=places[".bss"][2], block=block,
                relocations=len(relocs), imports=imports, folder="modules/")
    return out, info


def read_info(path: Path) -> dict:
    blob = path.read_bytes()
    if len(blob) < HEADER or struct.unpack_from("<I", blob)[0] != MAGIC:
        raise Refused("not a module file")
    (magic, hv, hb, size, crc, abi, kind, state_size, state_align, bulk_size, bulk_min, requests, state_version,
     machine, version) = struct.unpack_from("<IHHIIIIIIIIIHHI", blob, 0)
    if hv != VERSION or hb != HEADER:
        raise Refused(f"a module file of another format version ({hv}; this JimOS's is {VERSION}): rebuild it")
    image_at, image_bytes, block, _, dat, relocs_at, nrel, imports_at, nimp, strings_at, nstr, id_at, name_at = \
        struct.unpack_from("<13I", blob, 52)

    def s(at: int) -> str:
        end = blob.index(b"\0", strings_at + at)
        return blob[strings_at + at:end].decode()
    ok = zlib.crc32(blob[16:]) == crc and size == len(blob)
    if machine == MACHINE_HOST:
        return dict(id=s(id_at), name=s(name_at), version=f"{version >> 16}.{version >> 8 & 255}.{version & 255}",
                    kind=KINDS.get(kind, kind), abi=abi, machine="host (the simulator)", bytes=size, crc=f"{crc:08x}",
                    crc_ok=ok, folder="modules/", privileged=bool(requests & 1),
                    capabilities=capabilities_of(requests), changing=changing_of(capabilities_of(requests)),
                    settings=settings_of(KINDS.get(kind, ""), requests))
    return dict(id=s(id_at), name=s(name_at), version=f"{version >> 16}.{version >> 8 & 255}.{version & 255}",
                kind=KINDS.get(kind, kind), abi=abi, state_size=state_size, state_align=state_align,
                bulk_size=bulk_size, bulk_min=bulk_min, state_version=state_version,
                stack={f: v for f, v in zip(check_stack().module_file_stacks(),  # JIM_MODFILE_FIELDS of them
                                            struct.unpack_from(f"<{len(check_stack().module_file_stacks())}H", blob,
                                                               struct.unpack_from("<I", blob, 120)[0]))
                       if v},
                bytes=size, block=block, relocations=nrel,
                imports=[s(struct.unpack_from("<I", blob, imports_at + 4 * k)[0]) for k in range(nimp)],
                crc=f"{crc:08x}", crc_ok=ok, folder="modules/",
                privileged=bool(requests & 1), capabilities=capabilities_of(requests),
                changing=changing_of(capabilities_of(requests)), settings=settings_of(KINDS.get(kind, ""), requests))


def option(args: list[str], name: str, default: str | None = None) -> str | None:
    if name in args:
        i = args.index(name)
        if i + 1 >= len(args):
            sys.exit(f"mkjmod: {name} needs a value")
        return args[i + 1]
    return default


def main(argv: list[str]) -> int:
    args = argv[1:]
    if not args or args[0] in ("-h", "--help"):
        print(__doc__)
        return 2
    verb, rest = args[0], args[1:]
    values = {option(rest, o) for o in ("--out", "--build", "--manifest", "--descriptor", "--version", "--image", "--lib")}
    plain = [a for a in rest if not a.startswith("--") and a not in values]
    try:
        if verb == "build" and len(plain) == 1:
            manifest = option(rest, "--manifest")
            if not manifest and (Path(plain[0]) / "module.json").exists():  # the author's (ADR 0016), unchecked here
                manifest = str(Path(plain[0]) / "module.json")
            facts = option(rest, "--descriptor")
            out = option(rest, "--out")
            path, info = build_jmod(Path(plain[0]).resolve(), Path(out).resolve() if out else None,
                                    Path(option(rest, "--build", str(ROOT / "build" / "bfin-sim"))).resolve(),
                                    json.loads(Path(manifest).read_text()) if manifest else None,
                                    json.loads(Path(facts).read_text()) if facts else None,
                                    option(rest, "--version", "0.0.0"),
                                    Path(option(rest, "--image")).resolve() if option(rest, "--image") else None,
                                    lib_path=Path(option(rest, "--lib")).resolve() if option(rest, "--lib") else None)
            print(f"mkjmod: {path.relative_to(ROOT) if path.is_relative_to(ROOT) else path}: {info['id']} "
                  f"{info['version']}, {info['bytes']} bytes (code {info['code']}, rodata {info['rodata']}, data "
                  f"{info['data']}, bss {info['bss']}), {info['relocations']} relocations, {len(info['imports'])} "
                  f"imports; stack: {', '.join(f'{k} {v}' for k, v in info['stack'].items())}; goes in {info['folder']}")
            return 0
        if verb == "host" and len(plain) == 1 and option(rest, "--manifest") and option(rest, "--out"):
            manifest = json.loads(Path(option(rest, "--manifest")).read_text())
            if option(rest, "--version"):
                manifest["version"] = option(rest, "--version")  # a test's other version of the same library
            info = build_host(Path(plain[0]), Path(option(rest, "--out")), manifest)
            print(f"mkjmod: {option(rest, '--out')}: {info['id']} {info['version']}, {info['bytes']} bytes (host)")
            return 0
        if verb == "cfile" and len(plain) == 3:  # FILE OUT.h NAME: the file as a C array (tests/test_modfile.c)
            blob = Path(plain[0]).read_bytes()
            rows = ",\n".join("    " + ", ".join(f"0x{b:02x}" for b in blob[i:i + 16]) for i in range(0, len(blob), 16))
            Path(plain[1]).write_text(f"/* {Path(plain[0]).name}, by tools/mkjmod.py cfile */\n"
                                      f"static const unsigned char {plain[2]}[] = {{\n{rows}\n}};\n"
                                      f"static const unsigned {plain[2]}_bytes = {len(blob)}u;\n")
            return 0
        if verb == "manifests" and len(plain) == 2:  # MODULES_DIR OUT.h: each module.json's requests word, for C
            lines = ["/* What each module's module.json declares, as its file's header carries it (jim/modfile.h's",
                     " * requests word: the capabilities, the type's settings, privileged), for a test that links a",
                     " * module in and declares it to the core (jim_os_module_declare). By tools/mkjmod.py manifests. */",
                     "#ifndef JIM_MANIFEST_H", "#define JIM_MANIFEST_H"]
            for path in sorted(Path(plain[0]).glob("*/module.json")):
                name = re.sub(r"[^A-Z0-9]", "_", path.parent.name.upper())
                lines.append(f"#define JIM_MANIFEST_{name} 0x{requests_word(json.loads(path.read_text())):08X}u")
            Path(plain[1]).parent.mkdir(parents=True, exist_ok=True)
            Path(plain[1]).write_text("\n".join(lines + ["#endif", ""]))
            return 0
        if verb == "info" and len(plain) == 1:
            info = read_info(Path(plain[0]))
            if "--json" in rest:
                print(json.dumps(info, indent=2))
            else:
                for k, v in info.items():
                    if k == "settings":
                        v = ", ".join(f"{a}: {str(b).lower()}" for a, b in v.items()) or "none for its type"
                    print(f"{k:14} {', '.join(v) if isinstance(v, list) else v}")
            return 0 if info["crc_ok"] else 1
    except Refused as e:
        print(f"mkjmod: refused: {e}", file=sys.stderr)
        return 1
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
