#!/usr/bin/env python3
"""Mechanical enforcement of SAFETY.md. Exit status 0 only if every rule holds.

usage:
  check_safety.py              check the working tree (tracked + untracked, not ignored)
  check_safety.py --self-test  prove each rule catches a planted violation

Changing this file needs its own pull request (SAFETY.md, "Changing these rules").
"""
from __future__ import annotations

import re
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# Code that is (or may become) part of a device image.
DEVICE_DIRS = ("core/", "engines/", "platform/", "scenarios/", "bench/")
DEVICE_SUFFIXES = (".c", ".h", ".S", ".s", ".ld", ".def", ".inc")

OTP_MMR = (0xFFC03600, 0xFFC036FF)
OTP_BOOTROM_CALLS = {0xEF000018, 0xEF00001A, 0xEF00001C}
NFC_MMR = (0xFFC03700, 0xFFC037FF)
TWI_MMR = (0xFFC01400, 0xFFC014FF)
# S8: the panel controller's bus (GPIO ports F and G), port H (PH9, E19), the pin function registers, and the
# SPI controller (the Samsung panel's set-up, E25).
PANEL_MMR = ((0xFFC00700, 0xFFC0074F), (0xFFC01500, 0xFFC0154F), (0xFFC01700, 0xFFC0174F), (0xFFC03200, 0xFFC032FF),
             (0xFFC00500, 0xFFC005FF))  # and the SPI controller: the Samsung panel's set-up (E25)

# S3: files allowed to touch the NAND controller. Empty until a driver is proven.
NAND_DRIVER_FILES: tuple[str, ...] = ()
# S4: the only file allowed to touch the I2C controller.
TWI_DRIVER_FILES = ("platform/op1/twi.c",)
TWI_ALLOWLIST = "platform/op1/twi_allowlist.def"
TWI_READS = "platform/op1/twi_reads.def"
# S8: the only file allowed to touch the panel controller's bus and pin functions.
PANEL_DRIVER_FILES = ("platform/op1/panel.c",)
PANEL_SEQUENCE = "platform/op1/panel_sequence.def"
# S5: the only place that may address device volumes.
DEVICE_TOOL_DIR = "tools/device/"
# S6: file types that are Teenage Engineering material or device dumps.
# .key: TE-BOOT programs OTP from a .KEY file on its upload disk (S1, E15).
FORBIDDEN_SUFFIXES = (".op1", ".ldr", ".db", ".aif", ".aiff", ".nand", ".img", ".bin", ".key")
OTP_DUMP_SIZE = 8192

HEX = re.compile(r"0[xX]([0-9a-fA-F]{1,8})\b")
ASM_HIGH = re.compile(r"\.H\s*=\s*0[xX]([0-9a-fA-F]{1,4})\b")
ASM_LOW = re.compile(r"\.L\s*=\s*0[xX]([0-9a-fA-F]{1,4})\b")
OTP_NAMES = re.compile(r"\b(OTP_[A-Z0-9_]+|bfrom_Otp\w*)\b")
NFC_NAMES = re.compile(r"\bNFC_[A-Z0-9_]+\b")
TWI_NAMES = re.compile(r"\bTWI_[A-Z0-9_]+\b")
PANEL_NAMES = re.compile(r"\b(PORT[FGH][A-Z0-9_]*|PORT_MUX|PORT[FGH]_(FER|MUX|HYSTERESIS|DRIVE|SLEW)|SPI_[A-Z]+)\b")
# S8: the panel bus script's steps (platform/op1/panel_sequence.def documents each). Arguments, then the source.
PANEL_STEPS = {
    "SCRIPT": ("variant",), "BUS_PINS": (), "PPI_PINS": (), "WAIT_MS": ("int",), "CMD": ("word",),
    "WRITE": ("word",), "WRITE_READ": ("word",), "CMD_RUN": ("word", "int"), "ID": ("word", "int"),
    "CMD_PARAMS": ("word",), "PARAM": ("word",), "PARAM_RUN": ("word", "int"), "END": (),
    "TWI": ("byte", "byte", "byte"), "FRAME_CMD": ("word",), "PORTH_LOW": ("word",),
    "PORTH_PINS": ("word", "word"),
    "SPI_PINS": (), "SPI": ("byte", "byte", "byte"), "RGB_TIMERS": (), "RGB_START": (),
}
# S8: the Samsung panel's SPI packets: an index (0x70) or a data (0x72) start byte, then 16 bits (E24, E25).
PANEL_SPI_START = {0x70, 0x72}
# S8: the port H pins the panel script may drive low: PH9, which TE-BOOT drives low first (E19).
PANEL_PORTH_LOW = {0x0200}
# S8: port H's multiplexer and pin functions, as TE-BOOT sets them on the Samsung path (E28).
PANEL_PORTH_PINS = {(0x00CC, 0xFCFF)}
# S8: the probe step whose answer names each variant (platform/op1/panel.c, other_variant; E17). A variant's
# script must equal the DEFAULT script up to and including this step: the driver switches scripts there.
PANEL_PROBES = {"A": ("ID", "0x0004"), "B": ("ID", "0x00A1"), "C2": ("WRITE_READ", "0x0F15")}
PANEL_STEP = re.compile(r'^JIM_PANEL_([A-Z_]+)\((.*?)\s*"([^"]*)"\s*\)\s*$')
PANEL_SOURCE = re.compile(r"^P\d+ ")
# S4: the embedded codec (data sheet: Software Control Interface, CSB selects the address). Its entries may
# cite the data sheet ("DS ...") instead of a trace ("E<n>"), within limits checked in check_codec_entry.
CODEC_TWI_ADDRESSES = (0x1A, 0x1B)
CODEC_REGISTERS = set(range(10)) | {15}
TRACE_SOURCE = re.compile(r"^E\d+$")
DATASHEET_SOURCE = re.compile(r"^DS \S.*$")
# S4 reads (owner's approval, 2026-11-30): the codec's board check, and the expanders' registers TE-BOOT reads.
READ_ENTRY = re.compile(r'^JIM_TWI_READ\(\s*0x([0-9A-Fa-f]{2})\s*,\s*0x([0-9A-Fa-f]{2})\s*,\s*([0-9]+)\s*,\s*"([^"]*)"\s*\)$')
READ_SOURCE = re.compile(r"^E\d+( pair)?$")
READ_EXPANDERS = {0x20, 0x22, 0x23, 0x24, 0x25, 0x26}
READ_EXPANDER_LAST_REGISTER = 0x14
ALLOW_ENTRY = re.compile(
    r"^JIM_TWI_ALLOW\(\s*0x([0-9A-Fa-f]{2})\s*,\s*0x([0-9A-Fa-f]{2})\s*,\s*0x([0-9A-Fa-f]{2})\s*,\s*\"([^\"]*)\"\s*\)\s*$"
)


@dataclass
class Finding:
    rule: str
    path: str
    line: int
    message: str

    def __str__(self) -> str:
        return f"{self.rule}  {self.path}:{self.line}  {self.message}"


def in_range(value: int, bounds: tuple[int, int]) -> bool:
    return bounds[0] <= value <= bounds[1]


def addresses_in(text: str) -> list[int]:
    """Full 32-bit literals, plus Blackfin .H/.L halves loaded in the same file."""
    values = [int(m.group(1), 16) for m in HEX.finditer(text)]
    highs = {int(m.group(1), 16) for m in ASM_HIGH.finditer(text)}
    lows = {int(m.group(1), 16) for m in ASM_LOW.finditer(text)}
    values += [(h << 16) | l for h in highs for l in lows]
    return values


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def check_device_source(path: str, text: str) -> list[Finding]:
    findings: list[Finding] = []
    code = strip_comments(text)
    for number, line in enumerate(code.splitlines(), 1):
        values = addresses_in(line)
        if any(in_range(v, OTP_MMR) or v in OTP_BOOTROM_CALLS for v in values) or OTP_NAMES.search(line):
            findings.append(Finding("S1", path, number, "references OTP memory (never allowed)"))
        if path not in NAND_DRIVER_FILES and (any(in_range(v, NFC_MMR) for v in values) or NFC_NAMES.search(line)):
            findings.append(Finding("S3", path, number, "touches the NAND controller outside an approved driver"))
        if path not in TWI_DRIVER_FILES and (any(in_range(v, TWI_MMR) for v in values) or TWI_NAMES.search(line)):
            findings.append(Finding("S4", path, number, "touches the I2C controller outside the guarded driver"))
        if path not in PANEL_DRIVER_FILES and (
            any(in_range(v, r) for v in values for r in PANEL_MMR) or PANEL_NAMES.search(line)
        ):
            findings.append(Finding("S8", path, number, "touches the panel bus or pin functions outside the guarded driver"))
    # Split .H/.L loads can sit on different lines: check the whole file too.
    whole = addresses_in(code)
    if not findings:
        if any(in_range(v, OTP_MMR) or v in OTP_BOOTROM_CALLS for v in whole):
            findings.append(Finding("S1", path, 0, "assembles an OTP address from .H/.L halves"))
        if path not in NAND_DRIVER_FILES and any(in_range(v, NFC_MMR) for v in whole):
            findings.append(Finding("S3", path, 0, "assembles a NAND controller address from .H/.L halves"))
        if path not in TWI_DRIVER_FILES and any(in_range(v, TWI_MMR) for v in whole):
            findings.append(Finding("S4", path, 0, "assembles an I2C controller address from .H/.L halves"))
        if path not in PANEL_DRIVER_FILES and any(in_range(v, r) for v in whole for r in PANEL_MMR):
            findings.append(Finding("S8", path, 0, "assembles a panel bus or pin function address from .H/.L halves"))
    return findings


def check_codec_entry(register_byte: int, value_byte: int) -> str | None:
    """Why a data-sheet-sourced codec write is refused, or None. The codec takes 7-bit register R and 9-bit data D
    as two bytes: (R << 1 | D >> 8, D & 0xFF)."""
    register, data = register_byte >> 1, (register_byte & 1) << 8 | value_byte
    if register not in CODEC_REGISTERS:
        return f"codec register R{register} does not exist"
    if register == 15 and data != 0:
        return "codec reset (R15) takes only 0"
    if register in (2, 3) and (data & 0x7F) > 0x79:
        return "codec headphone volume above 0 dB"
    if register == 6 and data & 0x60:
        return "codec oscillator or clock output powered down"
    return None


def check_allowlist(path: str, text: str) -> list[Finding]:
    findings: list[Finding] = []
    seen: set[tuple[str, str, str]] = set()
    for number, line in enumerate(strip_comments(text).splitlines(), 1):
        line = line.strip()
        if not line:
            continue
        match = ALLOW_ENTRY.match(line)
        if not match:
            findings.append(Finding("S4", path, number, "not a well-formed JIM_TWI_ALLOW entry"))
            continue
        device, register, value, source = match.groups()
        if int(device, 16) > 0x77 or int(device, 16) < 0x08:
            findings.append(Finding("S4", path, number, "device is not a valid 7-bit address"))
        if not source.strip():
            findings.append(Finding("S4", path, number, "entry has no provenance"))
        elif DATASHEET_SOURCE.match(source):
            if int(device, 16) not in CODEC_TWI_ADDRESSES:
                findings.append(Finding("S4", path, number, "data sheet provenance is allowed only for the codec"))
            else:
                why = check_codec_entry(int(register, 16), int(value, 16))
                if why:
                    findings.append(Finding("S4", path, number, why))
        elif not TRACE_SOURCE.match(source):
            findings.append(Finding("S4", path, number, "source is neither a trace (E<n>) nor the data sheet (DS ...)"))
        key = (device.upper(), register.upper(), value.upper())
        if key in seen:
            findings.append(Finding("S4", path, number, "duplicate entry"))
        seen.add(key)
    return findings


def check_reads(path: str, text: str) -> list[Finding]:
    findings: list[Finding] = []
    seen: set[tuple[int, int, int]] = set()
    for number, line in enumerate(strip_comments(text).splitlines(), 1):
        line = line.strip()
        if not line:
            continue
        match = READ_ENTRY.match(line)
        if not match:
            findings.append(Finding("S4", path, number, "not a well-formed JIM_TWI_READ entry"))
            continue
        device, register, count, source = int(match[1], 16), int(match[2], 16), int(match[3]), match[4]
        if not READ_SOURCE.match(source):
            findings.append(Finding("S4", path, number, "read has no trace provenance (E<n> or E<n> pair)"))
        if count not in (1, 2):
            findings.append(Finding("S4", path, number, "a read is 1 or 2 bytes"))
        if device in CODEC_TWI_ADDRESSES:
            ok = register == 0x00 and count == 2
        elif device in READ_EXPANDERS:
            ok = register + count - 1 <= READ_EXPANDER_LAST_REGISTER
        elif device == 0x27:
            ok = register == 0x0C and count == 1
        elif device == 0x4A:  # the stock application's other codec (E44, E46): its chip-ID register only
            ok = register == 0x01 and count == 1
        else:
            ok = False
        if not ok:
            findings.append(Finding("S4", path, number, "read outside the approved devices and registers (SAFETY.md S4)"))
        if (device, register, count) in seen:
            findings.append(Finding("S4", path, number, "duplicate entry"))
        seen.add((device, register, count))
    return findings


def allowed_twi_writes() -> set[tuple[int, int, int]]:
    path = ROOT / TWI_ALLOWLIST
    if not path.is_file():
        return set()
    out = set()
    for line in strip_comments(path.read_text()).splitlines():
        match = ALLOW_ENTRY.match(line.strip())
        if match:
            out.add(tuple(int(x, 16) for x in match.groups()[:3]))
    return out


def check_panel_sequence(path: str, text: str, allowed: set[tuple[int, int, int]] | None = None) -> list[Finding]:
    findings: list[Finding] = []
    allowed = allowed_twi_writes() if allowed is None else allowed
    scripts: dict[str, list[tuple[str, tuple[str, ...]]]] = {}
    current: str | None = None
    pins = opened = ppi = spi = video = False
    frame_cmds = 0
    steps = 0

    def close_script(number: int) -> None:
        if current is None:
            return
        if opened:
            findings.append(Finding("S8", path, number, f"script {current}: a command's parameters are not ended"))
        if current == "SAMSUNG":
            if not video:
                findings.append(Finding("S8", path, number, "script SAMSUNG: never starts the video (RGB_START)"))
        elif not ppi:
            findings.append(Finding("S8", path, number, f"script {current}: never hands the bus to the PPI"))

    for number, line in enumerate(strip_comments(text).splitlines(), 1):
        line = line.strip()
        if not line:
            continue
        match = PANEL_STEP.match(line)
        kinds = PANEL_STEPS.get(match.group(1)) if match else None
        args = [a.strip() for a in match.group(2).split(",") if a.strip()] if match else []
        if kinds is None or len(args) != len(kinds):
            findings.append(Finding("S8", path, number, "not a well-formed JIM_PANEL_ step"))
            continue
        for kind, arg in zip(kinds, args):
            pattern = {"word": r"0x[0-9A-F]{4}", "byte": r"0x[0-9A-F]{2}", "int": r"[1-9]\d{0,5}",
                       "variant": r"DEFAULT|A|B|C2|SAMSUNG"}[kind]
            ok = re.fullmatch(pattern, arg) is not None
            if not ok:
                findings.append(Finding("S8", path, number, f"bad argument {arg!r}"))
        name = match.group(1)
        if not PANEL_SOURCE.match(match.group(3)):
            findings.append(Finding("S8", path, number, "step has no provenance (P<n> ...)"))
        if name == "SCRIPT":
            close_script(number)
            current = args[0]
            if current in scripts:
                findings.append(Finding("S8", path, number, f"second script for variant {current}"))
            if not scripts and current != "DEFAULT":
                findings.append(Finding("S8", path, number, "the first script must be DEFAULT's"))
            scripts[current] = []
            pins = opened = ppi = spi = video = False
            frame_cmds = 0
            continue
        if current is None:
            findings.append(Finding("S8", path, number, "step before any JIM_PANEL_SCRIPT"))
            current = "DEFAULT"
            scripts[current] = []
        scripts[current].append((name, tuple(args)))
        if name == "WAIT_MS" and args and args[0].isdigit() and int(args[0]) > 1000:
            findings.append(Finding("S8", path, number, "pause over a second"))
        if name == "ID" and args[-1].isdigit() and int(args[-1]) > 16:
            findings.append(Finding("S8", path, number, "more than 16 reads"))
        if name == "PORTH_LOW" and args and re.fullmatch(r"0x[0-9A-F]{4}", args[0]) \
                and int(args[0], 16) not in PANEL_PORTH_LOW:
            findings.append(Finding("S8", path, number, "port H pin not allowed to be driven"))
        if name == "PORTH_PINS" and len(args) == 2 and all(re.fullmatch(r"0x[0-9A-F]{4}", a) for a in args) \
                and (int(args[0], 16), int(args[1], 16)) not in PANEL_PORTH_PINS:
            findings.append(Finding("S8", path, number, "port H pin set-up not allowed"))
        samsung_step = name in ("SPI_PINS", "SPI", "RGB_TIMERS", "RGB_START", "PORTH_PINS")
        if samsung_step and current != "SAMSUNG":
            findings.append(Finding("S8", path, number, f"{name} outside the SAMSUNG script"))
        if current == "SAMSUNG" and name in ("BUS_PINS", "CMD", "CMD_RUN", "WRITE", "WRITE_READ", "ID",
                                             "CMD_PARAMS", "PARAM", "PARAM_RUN", "END", "PPI_PINS", "FRAME_CMD"):
            findings.append(Finding("S8", path, number, f"{name}: a parallel-bus step in the SAMSUNG script"))
        if name == "SPI_PINS":
            spi = True
        if name == "SPI":
            if not spi:
                findings.append(Finding("S8", path, number, "an SPI packet before SPI_PINS"))
            if args and re.fullmatch(r"0x[0-9A-F]{2}", args[0]) and int(args[0], 16) not in PANEL_SPI_START:
                findings.append(Finding("S8", path, number, "an SPI packet that is not an index (0x70) or data (0x72)"))
        if name == "RGB_START":
            video = True
        if name == "TWI" and all(re.fullmatch(r"0x[0-9A-F]{2}", a) for a in args):
            if tuple(int(a, 16) for a in args) not in allowed:
                findings.append(Finding("S8", path, number, "I2C write not in the S4 allowlist"))
        if name in ("PARAM", "PARAM_RUN", "END") and not opened:
            findings.append(Finding("S8", path, number, "a parameter or END outside a CMD_PARAMS"))
        elif opened and name not in ("PARAM", "PARAM_RUN", "END"):
            findings.append(Finding("S8", path, number, "another step inside a command's parameters"))
        opened = name == "CMD_PARAMS" or (opened and name in ("PARAM", "PARAM_RUN"))
        if ppi and name != "FRAME_CMD":
            findings.append(Finding("S8", path, number, "a step after the bus was handed to the PPI"))
        if name == "FRAME_CMD":
            frame_cmds += 1
            if not ppi or frame_cmds > 1:
                findings.append(Finding("S8", path, number, "FRAME_CMD only once, after PPI_PINS"))
        if name == "PPI_PINS":
            ppi = True
        if name == "BUS_PINS":
            pins = True
        elif name not in ("WAIT_MS", "PPI_PINS", "TWI", "FRAME_CMD", "PORTH_LOW", "PORTH_PINS", "SPI_PINS", "SPI",
                          "RGB_TIMERS", "RGB_START") and not pins:
            findings.append(Finding("S8", path, number, "bus traffic before the bus pins are set up"))
        steps += 1
    close_script(0)
    if steps == 0:
        findings.append(Finding("S8", path, 0, "sequence has no steps"))
    default = scripts.get("DEFAULT", [])
    for variant, script in scripts.items():
        if variant in ("DEFAULT", "SAMSUNG"):  # SAMSUNG is chosen by the codec before any panel traffic (E24)
            continue
        shared = next((i for i, (a, b) in enumerate(zip(default, script)) if a != b), min(len(default), len(script)))
        probe, word = PANEL_PROBES[variant]
        at = next((i for i, (n, a) in enumerate(default) if n == probe and a[0] == word), None)
        if at is None or at >= shared:
            findings.append(Finding("S8", path, 0, f"script {variant} is not the DEFAULT script up to and "
                                                   f"including the probe that names {variant}"))
    return findings


def check_any_file(path: str, data: bytes) -> list[Finding]:
    findings: list[Finding] = []
    lower = path.lower()
    if lower.endswith(FORBIDDEN_SUFFIXES) or "te-boot" in Path(lower).name:
        findings.append(Finding("S6", path, 0, "TE firmware/asset or device dump file type; keep it in local/"))
    elif len(data) == OTP_DUMP_SIZE and b"\0" in data:
        findings.append(Finding("S6", path, 0, "binary of exactly OTP size; looks like an OTP dump"))
    if not path.startswith(DEVICE_TOOL_DIR) and path.endswith((".py", ".sh", ".c")) and b"/Volumes/" in data:
        if path != "tools/check_safety.py":
            findings.append(Finding("S5", path, 0, f"addresses device volumes outside {DEVICE_TOOL_DIR}"))
    return findings


def check_file(path: str, data: bytes) -> list[Finding]:
    findings = check_any_file(path, data)
    if path.startswith(DEVICE_DIRS) and path.endswith(DEVICE_SUFFIXES):
        text = data.decode("utf-8", errors="replace")
        if path == TWI_ALLOWLIST:
            findings += check_allowlist(path, text)
        elif path == TWI_READS:
            findings += check_reads(path, text)
        elif path == PANEL_SEQUENCE:
            findings += check_panel_sequence(path, text)
        else:
            findings += check_device_source(path, text)
    return findings


def repo_files() -> list[str]:
    out = subprocess.run(
        ["git", "ls-files", "--cached", "--others", "--exclude-standard", "-z"],
        cwd=ROOT, capture_output=True, check=True,
    ).stdout
    return sorted(p for p in out.decode().split("\0") if p)


def check_tree() -> int:
    findings: list[Finding] = []
    files = repo_files()
    for path in files:
        full = ROOT / path
        if full.is_file():
            findings += check_file(path, full.read_bytes())
    if not (ROOT / TWI_ALLOWLIST).is_file():
        findings.append(Finding("S4", TWI_ALLOWLIST, 0, "allowlist file is missing"))
    if not (ROOT / TWI_READS).is_file():
        findings.append(Finding("S4", TWI_READS, 0, "read list file is missing"))
    if not (ROOT / PANEL_SEQUENCE).is_file():
        findings.append(Finding("S8", PANEL_SEQUENCE, 0, "panel sequence file is missing"))
    for finding in findings:
        print(finding)
    print(f"safety: {len(files)} files, {len(findings)} findings")
    return 1 if findings else 0


def self_test() -> int:
    """Each planted violation must be caught, and clean code must pass."""
    cases = [
        ("S4", TWI_READS, b"JIM_TWI_READ(0x09, 0x00, 1, \"E3\")\n"),         # the power manager: not approved
        ("S4", TWI_READS, b"JIM_TWI_READ(0x22, 0x14, 2, \"E3 pair\")\n"),    # reaches OLATB, past 0x14
        ("S4", TWI_READS, b"JIM_TWI_READ(0x22, 0x12, 3, \"E33\")\n"),        # three bytes
        ("S4", TWI_READS, b"JIM_TWI_READ(0x22, 0x12, 2, \"guess\")\n"),      # no trace provenance
        ("S4", TWI_READS, b"JIM_TWI_READ(0x27, 0x12, 1, \"E3\")\n"),         # 0x27: only register 0x0C
        ("S4", TWI_READS, b"JIM_TWI_READ(0x1A, 0x02, 2, \"E25\")\n"),        # the codec: only register 0
        ("S4", TWI_READS, b"JIM_TWI_READ(0x4A, 0x02, 1, \"E44\")\n"),        # 0x4A: only register 0x01
        ("S4", TWI_READS, b"JIM_TWI_READ(0x22, 0x12, 2)\n"),                  # malformed
        ("S1", "core/x.c", b"#define OTP_CTL 0xFFC03600\n"),
        ("S1", "platform/op1/a.S", b"P0.H = 0xFFC0;\nP0.L = 0x3604;\n"),
        ("S1", "engines/e/e.c", b"void (*f)(void) = (void *)0xEF00001C;\n"),
        ("S3", "platform/op1/nand.c", b"*(volatile short *)0xFFC03700 = 1;\n"),
        ("S4", "platform/op1/codec.c", b"x = TWI_MASTER_CTL;\n"),
        ("S4", TWI_ALLOWLIST, b"JIM_TWI_ALLOW(0x09, 0x02, 0x03, \"\")\n"),
        ("S4", TWI_ALLOWLIST, b"JIM_TWI_ALLOW(0x09, 0x02, 0x03, \"DS BF52xC Rev.A p20\")\n"),
        ("S4", TWI_ALLOWLIST, b"JIM_TWI_ALLOW(0x1A, 0x04, 0x7F, \"DS BF52xC Rev.A p17\")\n"),
        ("S4", TWI_ALLOWLIST, b"JIM_TWI_ALLOW(0x1A, 0x0C, 0x67, \"DS BF52xC Rev.A p19\")\n"),
        ("S4", TWI_ALLOWLIST, b"JIM_TWI_ALLOW(0x1A, 0x16, 0x00, \"DS BF52xC Rev.A p20\")\n"),
        ("S4", TWI_ALLOWLIST, b"JIM_TWI_ALLOW(0x1A, 0x1E, 0x01, \"DS BF52xC Rev.A p20\")\n"),
        ("S4", TWI_ALLOWLIST, b"JIM_TWI_ALLOW(0x20, 0x00, 0xFF, \"guess\")\n"),
        ("S5", "tools/flash.py", b"open('/Volumes/OP-1/x', 'wb')\n"),
        ("S8", "platform/op1/display.c", b"*(volatile short *)0xFFC00708 = 0x0800;\n"),
        ("S8", "platform/op1/keys.S", b"P0.H = 0xFFC0;\nP0.L = 0x1530;\n"),
        ("S8", "core/x.c", b"PORTG_FER = 0;\n"),
        ("S8", PANEL_SEQUENCE, b"JIM_PANEL_SCRIPT(DEFAULT, \"P1 script\")\n" b"JIM_PANEL_STEP(0x20, 0x01, \"P1 #1\")\n"),
        ("S8", PANEL_SEQUENCE, b"JIM_PANEL_SCRIPT(DEFAULT, \"P1 script\")\n" b"JIM_PANEL_BUS_PINS(\"P1 #1\")\nJIM_PANEL_WRITE(0x2001, \"\")\n"),
        ("S8", PANEL_SEQUENCE, b"JIM_PANEL_SCRIPT(DEFAULT, \"P1 script\")\n" b"JIM_PANEL_BUS_PINS(\"P1 #1\")\nJIM_PANEL_WRITE(0x201, \"P1 #2\")\n"),
        ("S8", PANEL_SEQUENCE, b"JIM_PANEL_SCRIPT(DEFAULT, \"P1 script\")\n" b"JIM_PANEL_WRITE(0x2001, \"P1 #2\")\n"),
        ("S8", PANEL_SEQUENCE, b"JIM_PANEL_SCRIPT(DEFAULT, \"P1 script\")\n" b"JIM_PANEL_BUS_PINS(\"P1 #1\")\nJIM_PANEL_WAIT_MS(5000, \"P1 #2\")\n"),
        ("S8", PANEL_SEQUENCE, b"JIM_PANEL_SCRIPT(DEFAULT, \"P1 script\")\n" b"JIM_PANEL_BUS_PINS(\"P1 #1\")\nJIM_PANEL_POKE(0x2001, \"P1 #2\")\n"),
        ("S8", PANEL_SEQUENCE, b"JIM_PANEL_SCRIPT(DEFAULT, \"P1 script\")\n" b"JIM_PANEL_TWI(0x09, 0x02, 0x07, \"P1 twi 1\")\n"),
        ("S8", PANEL_SEQUENCE, b"JIM_PANEL_SCRIPT(DEFAULT, \"P1 script\")\n" b"JIM_PANEL_BUS_PINS(\"P1 #1\")\nJIM_PANEL_PARAM(0x0001, \"P1 #2\")\n"
                               b"JIM_PANEL_PPI_PINS(\"P1 PPI switch\")\n"),
        ("S8", PANEL_SEQUENCE, b"JIM_PANEL_SCRIPT(DEFAULT, \"P1 script\")\n" b"JIM_PANEL_BUS_PINS(\"P1 #1\")\nJIM_PANEL_CMD_PARAMS(0x002A, \"P1 #2\")\n"
                               b"JIM_PANEL_PPI_PINS(\"P1 PPI switch\")\n"),
        ("S8", PANEL_SEQUENCE, b"JIM_PANEL_SCRIPT(DEFAULT, \"P1 script\")\n" b"JIM_PANEL_BUS_PINS(\"P1 #1\")\nJIM_PANEL_PPI_PINS(\"P1 PPI switch\")\n"
                               b"JIM_PANEL_CMD(0x0011, \"P1 #2\")\n"),
        ("S8", PANEL_SEQUENCE, b"JIM_PANEL_SCRIPT(DEFAULT, \"P1 script\")\n" b"JIM_PANEL_BUS_PINS(\"P1 #1\")\nJIM_PANEL_CMD(0x0011, \"P1 #2\")\n"),
        ("S8", PANEL_SEQUENCE, b"JIM_PANEL_SCRIPT(A, \"P2 script\")\nJIM_PANEL_BUS_PINS(\"P2 #1\")\n"
                               b"JIM_PANEL_PPI_PINS(\"P2 PPI switch\")\n"),
        ("S8", PANEL_SEQUENCE, b"JIM_PANEL_SCRIPT(DEFAULT, \"P1 script\")\n" b"JIM_PANEL_BUS_PINS(\"P1 #1\")\nJIM_PANEL_ID(0x0004, 5, \"P1 #2\")\n"
                         b"JIM_PANEL_PPI_PINS(\"P1 PPI switch\")\n"
                               b"JIM_PANEL_SCRIPT(A, \"P2 script\")\nJIM_PANEL_BUS_PINS(\"P2 #1\")\nJIM_PANEL_CMD(0x0011, \"P2 #2\")\n"
                               b"JIM_PANEL_PPI_PINS(\"P2 PPI switch\")\n"),
        ("S8", PANEL_SEQUENCE, b"JIM_PANEL_SCRIPT(DEFAULT, \"P1 script\")\n" b"JIM_PANEL_PORTH_LOW(0x0100, \"P1 porth 1\")\n"
                               b"JIM_PANEL_BUS_PINS(\"P1 #1\")\nJIM_PANEL_PPI_PINS(\"P1 PPI switch\")\n"),
        ("S8", "platform/op1/keys.c", b"PORTHIO_DIR = 0;\n"),
        ("S8", PANEL_SEQUENCE, b"JIM_PANEL_SCRIPT(DEFAULT, \"P1 script\")\nJIM_PANEL_BUS_PINS(\"P1 #1\")\nJIM_PANEL_PPI_PINS(\"P1 PPI switch\")\n" b"JIM_PANEL_SCRIPT(SAMSUNG, \"P3 script\")\n" b"JIM_PANEL_PORTH_PINS(0x00CC, 0xFFFF, \"P3 porth_pins 1\")\n"
                               b"JIM_PANEL_RGB_START(\"P3 rgb\")\n"),
        ("S8", PANEL_SEQUENCE, b"JIM_PANEL_SCRIPT(DEFAULT, \"P1 script\")\nJIM_PANEL_PORTH_PINS(0x00CC, 0xFCFF, \"P1 porth_pins 1\")\n"
                               b"JIM_PANEL_BUS_PINS(\"P1 #1\")\nJIM_PANEL_PPI_PINS(\"P1 PPI switch\")\n"),
        ("S8", PANEL_SEQUENCE, b"JIM_PANEL_SCRIPT(DEFAULT, \"P1 script\")\nJIM_PANEL_BUS_PINS(\"P1 #1\")\nJIM_PANEL_PPI_PINS(\"P1 PPI switch\")\n" b"JIM_PANEL_SCRIPT(SAMSUNG, \"P3 script\")\n" b"JIM_PANEL_SPI(0x70, 0x00, 0x02, \"P3 spi 1\")\n"
                               b"JIM_PANEL_RGB_START(\"P3 rgb\")\n"),
        ("S8", PANEL_SEQUENCE, b"JIM_PANEL_SCRIPT(DEFAULT, \"P1 script\")\nJIM_PANEL_BUS_PINS(\"P1 #1\")\nJIM_PANEL_PPI_PINS(\"P1 PPI switch\")\n" b"JIM_PANEL_SCRIPT(SAMSUNG, \"P3 script\")\n" b"JIM_PANEL_SPI_PINS(\"P3 s\")\nJIM_PANEL_SPI(0x71, 0x00, 0x02, \"P3 spi 1\")\n"
                               b"JIM_PANEL_RGB_START(\"P3 rgb\")\n"),
        ("S8", PANEL_SEQUENCE, b"JIM_PANEL_SCRIPT(DEFAULT, \"P1 script\")\nJIM_PANEL_BUS_PINS(\"P1 #1\")\nJIM_PANEL_PPI_PINS(\"P1 PPI switch\")\n" b"JIM_PANEL_SCRIPT(SAMSUNG, \"P3 script\")\n" b"JIM_PANEL_SPI_PINS(\"P3 s\")\nJIM_PANEL_SPI(0x70, 0x00, 0x02, \"P3 spi 1\")\n"),
        ("S8", PANEL_SEQUENCE, b"JIM_PANEL_SCRIPT(DEFAULT, \"P1 script\")\nJIM_PANEL_SPI_PINS(\"P1 s\")\n"
                               b"JIM_PANEL_BUS_PINS(\"P1 #1\")\nJIM_PANEL_PPI_PINS(\"P1 PPI switch\")\n"),
        ("S8", "platform/op1/display.c", b"#define SPI_CTL (*(volatile short *)0xFFC00500)\n"),
        ("S6", "local-copy/OP1_vdk.ldr", b"\0"),
        ("S6", "data/dump.dat", b"\0" * OTP_DUMP_SIZE),
        ("S6", "release/JIMOS.KEY", b"x"),
    ]
    failures = 0
    for rule, path, data in cases:
        if not any(f.rule == rule for f in check_file(path, data)):
            print(f"self-test FAILED: {rule} not raised for {path}")
            failures += 1
    clean = [
        ("core/dsp/src/x.c", b"/* OTP_CONTROL lives at 0xFFC03600 */\nint x = 0x7FFF;\n"),
        (TWI_ALLOWLIST, b"JIM_TWI_ALLOW(0x09, 0x02, 0x03, \"E3\")\n"),
        (TWI_ALLOWLIST, b"JIM_TWI_ALLOW(0x1A, 0x05, 0x61, \"DS BF52xC Rev.A p17\")\n"),
        (TWI_READS, b"JIM_TWI_READ(0x22, 0x12, 2, \"E33\")\nJIM_TWI_READ(0x22, 0x12, 1, \"E3\")\n"
                    b"JIM_TWI_READ(0x23, 0x13, 2, \"E3 pair\")\nJIM_TWI_READ(0x1A, 0x00, 2, \"E25\")\n"
                    b"JIM_TWI_READ(0x27, 0x0C, 1, \"E3\")\n"),
        ("platform/op1/twi.c", b"#define TWI_BASE 0xFFC01400\n"),
        ("platform/op1/panel.c", b"#define PORTF_BASE 0xFFC00700\n"),
        (PANEL_SEQUENCE, b"JIM_PANEL_SCRIPT(DEFAULT, \"P1 script\")\n" b"JIM_PANEL_BUS_PINS(\"P1 #1\")\n"
                         b"JIM_PANEL_CMD_RUN(0x0000, 96000, \"P1 #2\")\nJIM_PANEL_ID(0x0004, 5, \"P1 #3\")\n"
                         b"JIM_PANEL_PPI_PINS(\"P1 PPI switch\")\n"
                         b"JIM_PANEL_SCRIPT(A, \"P2 script\")\nJIM_PANEL_BUS_PINS(\"P2 #1\")\nJIM_PANEL_CMD_RUN(0x0000, 96000, \"P2 #2\")\n"
                         b"JIM_PANEL_ID(0x0004, 5, \"P2 #3\")\nJIM_PANEL_CMD_PARAMS(0x002C, \"P2 #4\")\n"
                         b"JIM_PANEL_PARAM_RUN(0x0000, 153600, \"P2 #4\")\nJIM_PANEL_END(\"P2 #4\")\n"
                         b"JIM_PANEL_PPI_PINS(\"P2 PPI switch\")\nJIM_PANEL_FRAME_CMD(0x002C, \"P2 #5-9\")\n"
                         b"JIM_PANEL_SCRIPT(SAMSUNG, \"P3 script\")\n" b"JIM_PANEL_TWI(0x20, 0x14, 0x00, \"P3 twi 1\")\nJIM_PANEL_SPI_PINS(\"P3 s\")\n"
                         b"JIM_PANEL_SPI(0x70, 0x00, 0x02, \"P3 spi 1\")\nJIM_PANEL_SPI(0x72, 0x01, 0x92, \"P3 spi 2\")\n"
                         b"JIM_PANEL_RGB_TIMERS(\"P3 t\")\nJIM_PANEL_RGB_START(\"P3 r\")\n"),
        ("platform/op1/src/op1_display.c", b"#define PPI_CONTROL 0xFFC01000\n#define DMA0 0xFFC00C00\n"),
    ]
    for path, data in clean:
        found = check_file(path, data)
        if found:
            print(f"self-test FAILED: false positive on {path}: {found[0]}")
            failures += 1
    print(f"safety self-test: {len(cases) + len(clean)} cases, {failures} failures")
    return 1 if failures else 0


if __name__ == "__main__":
    if sys.argv[1:] == ["--self-test"]:
        sys.exit(self_test())
    if sys.argv[1:]:
        print(__doc__, file=sys.stderr)
        sys.exit(2)
    sys.exit(check_tree())
