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
DEVICE_DIRS = ("core/", "modules/", "engines/", "platform/", "scenarios/", "bench/")
DEVICE_SUFFIXES = (".c", ".h", ".S", ".s", ".ld", ".def", ".inc")

OTP_MMR = (0xFFC03600, 0xFFC036FF)
OTP_BOOTROM_CALLS = {0xEF000018, 0xEF00001A, 0xEF00001C}
NFC_MMR = (0xFFC03700, 0xFFC037FF)
TWI_MMR = (0xFFC01400, 0xFFC014FF)
# S8: the panel controller's bus (GPIO ports F and G), port H (PH9, E19), the pin function registers, and the
# SPI controller (the Samsung panel's set-up, E25).
PANEL_MMR = ((0xFFC00700, 0xFFC0074F), (0xFFC01500, 0xFFC0154F), (0xFFC01700, 0xFFC0174F), (0xFFC03200, 0xFFC032FF),
             (0xFFC00500, 0xFFC005FF))  # and the SPI controller: the Samsung panel's set-up (E25)

# S3: files allowed to touch the NAND controller.
# The write driver (ADR 0011, E134): the storage area only, its checks before every command, proved in op1emu. Linked
# only where the build files name it as NAND_WRITE_IMAGES allows: emulator images, and JIM_OS_NAND_SOURCES (the
# storage in every jimos-os image: the owner's approval after the first write, E115, 2026-12-03; ADR 0011).
NAND_DRIVER_FILES: tuple[str, ...] = ("platform/op1/src/nand_write.c",)
NAND_WRITE_IMAGES = re.compile(r"jim_op1_image\(jimos-emu-[a-z0-9-]+ |^set\(JIM_OS_NAND_SOURCES ")
# S3 (the owner's approval, 2026-12-03, docs/plans/m6-storage.md): read-only NAND code. It may touch the controller
# but can't change the chip: none of the NAND's program, erase, feature or OTP command bytes as constants, and never
# the controller's data-write or page-control registers.
NAND_READ_ONLY_FILES = ("platform/op1/src/nand_read.c",)
NAND_WRITE_OPCODES = re.compile(r"\b0[xX](80|81|85|10|11|15|60|[dD]0|[dD]1|[eE][fF]|[eE][dD]|[eE][cC]|[aA]0|[aA]5)[uU]?\b")
NAND_WRITE_REGS = re.compile(r"\bNFC_(DATA_WR|PGCTL)\b|\b0[xX][fF][fF][cC]0372[8]\b|\b0[xX][fF][fF][cC]03748\b")
# S4: the only file allowed to touch the I2C controller.
TWI_DRIVER_FILES = ("platform/op1/twi.c",)
TWI_ALLOWLIST = "platform/op1/twi_allowlist.def"
TWI_READS = "platform/op1/twi_reads.def"
# S8: the only file allowed to touch the panel controller's bus and pin functions.
PANEL_DRIVER_FILES = ("platform/op1/panel.c",)
PANEL_SEQUENCE = "platform/op1/panel_sequence.def"
# S11 (the owner's approval, 2026-12-09): the processor's real-time clock. One file may name its registers. There, only
# RTC_STAT (the time), RTC_ISTAT (read: the write-pending bit) and RTC_PREN appear; the only writes are a plain
# assignment to RTC_STAT and `RTC_PREN = 1`. The alarm, the stopwatch and the interrupt control are never named.
RTC_MMR = (0xFFC00300, 0xFFC003FF)
RTC_DRIVER_FILES = ("platform/op1/src/rtc.c",)
RTC_ADDRESSES = {0xFFC00300, 0xFFC00308, 0xFFC00314}  # RTC_STAT, RTC_ISTAT, RTC_PREN (HRM rev 1.2 Table A-5, pA-6)
RTC_NAMES = re.compile(r"\bRTC_(STAT|ICTL|ISTAT|SWCNT|ALARM|PREN)\b")
RTC_NEVER = re.compile(r"\bRTC_(ICTL|SWCNT|ALARM)\b")
RTC_ASSIGN = re.compile(r"\bRTC_(STAT|ISTAT|PREN)\s*((?:<<|>>|[-+*/%&|^])?=)(?!=)\s*([^;]*)")
RTC_STEP = re.compile(r"(\+\+|--)\s*RTC_(STAT|ISTAT|PREN)\b|\bRTC_(STAT|ISTAT|PREN)\s*(\+\+|--)|(?<!&)&\s*RTC_(STAT|ISTAT|PREN)\b")
# S5: the only place that may address device volumes.
DEVICE_TOOL_DIR = "tools/device/"
# S6: file types that are Teenage Engineering material or device dumps.
# .key: TE-BOOT programs OTP from a .KEY file on its upload disk (S1, E15).
FORBIDDEN_SUFFIXES = (".op1", ".ldr", ".db", ".aif", ".aiff", ".nand", ".img", ".bin", ".key")
OTP_DUMP_SIZE = 8192

# A C integer suffix (0xFFC03600u, UL) is part of the literal: without it here, a suffixed address matched nothing.
HEX = re.compile(r"0[xX]([0-9a-fA-F]{1,8})(?:[uU][lL]{0,2}|[lL]{1,2}[uU]?)?\b")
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
# S4: the embedded codec (data sheet: Software Control Interface, CSB selects the address). Data-sheet entries
# ("DS ...") for it are checked against its limits in check_codec_entry.
CODEC_TWI_ADDRESSES = (0x1A, 0x1B)
CODEC_REGISTERS = set(range(10)) | {15}
# S4's power devices: the power manager (LTC3576), the speaker amplifier, and expander 0x20 (the panel's supply and
# reset). Their entries need evidence from TE's firmware (E<n>), never a data sheet alone.
POWER_DEVICES = {0x09, 0x58, 0x20}
TRACE_SOURCE = re.compile(r"^E\d+$")
DATASHEET_SOURCE = re.compile(r"^DS \S.*$")
# S4 reads: any register of any device, 1 or 2 bytes, with a source. A read changes no setting.
READ_ENTRY = re.compile(r'^JIM_TWI_READ\(\s*0x([0-9A-Fa-f]{2})\s*,\s*0x([0-9A-Fa-f]{2})\s*,\s*([0-9]+)\s*,\s*"([^"]*)"\s*\)$')
# S4 (the owner's approval, 2026-12-08): a status read, the device's address and the bytes read, no register byte.
STATUS_READ_ENTRY = re.compile(r'^JIM_TWI_STATUS_READ\(\s*0x([0-9A-Fa-f]{2})\s*,\s*([0-9]+)\s*,\s*"([^"]*)"\s*\)$')
READ_SOURCE = re.compile(r"^(E\d+( pair)?|DS \S.*)$")
# S4 (the owner's approval, 2026-12-08): a command, a whole byte string to a command-driven device; and one with a
# 16-bit big-endian field at byte `at` that may range from `low` to `high`.
COMMAND_RANGE_ENTRY = re.compile(r'^JIM_TWI_COMMAND_RANGE\(\s*0x([0-9A-Fa-f]{2})\s*,\s*([0-9]+)\s*,\s*"([^"]*)"\s*,\s*([0-9]+)\s*,\s*([0-9]+)\s*,\s*([0-9]+)\s*((?:,\s*0x[0-9A-Fa-f]{2}\s*)+)\)$')
COMMAND_ENTRY = re.compile(r'^JIM_TWI_COMMAND\(\s*0x([0-9A-Fa-f]{2})\s*,\s*([0-9]+)\s*,\s*"([^"]*)"\s*((?:,\s*0x[0-9A-Fa-f]{2}\s*)+)\)$')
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
        nand_ok = path in NAND_DRIVER_FILES or path in NAND_READ_ONLY_FILES
        if not nand_ok and (any(in_range(v, NFC_MMR) for v in values) or NFC_NAMES.search(line)):
            findings.append(Finding("S3", path, number, "touches the NAND controller outside an approved driver"))
        if path in NAND_READ_ONLY_FILES and (NAND_WRITE_OPCODES.search(line) or NAND_WRITE_REGS.search(line)):
            findings.append(Finding("S3", path, number, "a write, erase, feature or OTP command in read-only NAND code"))
        if path not in TWI_DRIVER_FILES and (any(in_range(v, TWI_MMR) for v in values) or TWI_NAMES.search(line)):
            findings.append(Finding("S4", path, number, "touches the I2C controller outside the guarded driver"))
        if path not in PANEL_DRIVER_FILES and (
            any(in_range(v, r) for v in values for r in PANEL_MMR) or PANEL_NAMES.search(line)
        ):
            findings.append(Finding("S8", path, number, "touches the panel bus or pin functions outside the guarded driver"))
        if path not in RTC_DRIVER_FILES:
            if any(in_range(v, RTC_MMR) for v in values) or RTC_NAMES.search(line):
                findings.append(Finding("S11", path, number, "touches the real-time clock outside its driver"))
        else:
            if any(in_range(v, RTC_MMR) and v not in RTC_ADDRESSES for v in values) or RTC_NEVER.search(line):
                findings.append(Finding("S11", path, number,
                                        "the clock's alarm, stopwatch or interrupt control (never touched)"))
            for assign in RTC_ASSIGN.finditer(line):
                register, operator, value = assign.group(1), assign.group(2), assign.group(3).strip()
                if register == "STAT" and operator == "=":
                    continue  # the time: validated by the core, the day count by the driver
                if register == "PREN" and operator == "=" and re.fullmatch(r"1[uU]?", value):
                    continue  # the prescaler started: the only value (E84; HRM p14-5)
                findings.append(Finding("S11", path, number, f"a write to RTC_{register} the rules don't list"))
            if RTC_STEP.search(line):
                findings.append(Finding("S11", path, number, "a clock register changed in place, or its address taken"))
    # Split .H/.L loads can sit on different lines: check the whole file too.
    whole = addresses_in(code)
    if not findings:
        if any(in_range(v, OTP_MMR) or v in OTP_BOOTROM_CALLS for v in whole):
            findings.append(Finding("S1", path, 0, "assembles an OTP address from .H/.L halves"))
        if path not in NAND_DRIVER_FILES and path not in NAND_READ_ONLY_FILES and any(in_range(v, NFC_MMR) for v in whole):
            findings.append(Finding("S3", path, 0, "assembles a NAND controller address from .H/.L halves"))
        if path not in TWI_DRIVER_FILES and any(in_range(v, TWI_MMR) for v in whole):
            findings.append(Finding("S4", path, 0, "assembles an I2C controller address from .H/.L halves"))
        if path not in PANEL_DRIVER_FILES and any(in_range(v, r) for v in whole for r in PANEL_MMR):
            findings.append(Finding("S8", path, 0, "assembles a panel bus or pin function address from .H/.L halves"))
        if any(in_range(v, RTC_MMR) and (path not in RTC_DRIVER_FILES or v not in RTC_ADDRESSES) for v in whole):
            findings.append(Finding("S11", path, 0, "assembles a real-time clock address from .H/.L halves"))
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
    seen: set[tuple] = set()
    command_devices: dict[int, int] = {}
    register_write_devices: dict[int, int] = {}
    for number, line in enumerate(strip_comments(text).splitlines(), 1):
        line = line.strip()
        if not line:
            continue
        ranged = COMMAND_RANGE_ENTRY.match(line)
        if ranged:
            device_c = int(ranged[1], 16)
            data = [int(b, 16) for b in re.findall(r"0x([0-9A-Fa-f]{2})", ranged[7])]
            at, low, high = int(ranged[4]), int(ranged[5]), int(ranged[6])
            if int(ranged[2]) != len(data) or not 1 <= len(data) <= 8:
                findings.append(Finding("S4", path, number, "a command's length isn't its bytes' count (1 to 8)"))
            if at + 2 > len(data) or at < 1:
                findings.append(Finding("S4", path, number, "a command's ranged field must be two bytes after its first"))
            if not low <= high <= 0xFFFF:
                findings.append(Finding("S4", path, number, "a command's range must be low <= high <= 0xFFFF"))
            if device_c in POWER_DEVICES:
                findings.append(Finding("S4", path, number, "a power device takes no commands"))
            if not ranged[3].strip() or not (DATASHEET_SOURCE.match(ranged[3]) or TRACE_SOURCE.match(ranged[3])):
                findings.append(Finding("S4", path, number, "command has no provenance"))
            command_devices.setdefault(device_c, number)
            continue
        command = COMMAND_ENTRY.match(line)
        if command:
            device_c = int(command[1], 16)
            data = [int(b, 16) for b in re.findall(r"0x([0-9A-Fa-f]{2})", command[4])]
            if int(command[2]) != len(data):
                findings.append(Finding("S4", path, number, "a command's length isn't its bytes' count"))
            if not 1 <= len(data) <= 8:
                findings.append(Finding("S4", path, number, "a command is 1 to 8 bytes"))
            if device_c in POWER_DEVICES:
                findings.append(Finding("S4", path, number, "a power device takes no commands"))
            if not command[3].strip() or not (DATASHEET_SOURCE.match(command[3]) or TRACE_SOURCE.match(command[3])):
                findings.append(Finding("S4", path, number, "command has no provenance"))
            key = ("command", device_c, tuple(data))
            if key in seen:
                findings.append(Finding("S4", path, number, "duplicate entry"))
            seen.add(key)
            command_devices.setdefault(device_c, number)
            continue
        match = ALLOW_ENTRY.match(line)
        if not match:
            findings.append(Finding("S4", path, number, "not a well-formed JIM_TWI_ALLOW entry"))
            continue
        device, register, value, source = match.groups()
        register_write_devices.setdefault(int(device, 16), number)
        if int(device, 16) > 0x77 or int(device, 16) < 0x08:
            findings.append(Finding("S4", path, number, "device is not a valid 7-bit address"))
        if not source.strip():
            findings.append(Finding("S4", path, number, "entry has no provenance"))
        elif DATASHEET_SOURCE.match(source):
            if int(device, 16) in POWER_DEVICES:
                findings.append(Finding("S4", path, number,
                                        "a power device's value needs evidence from TE's firmware (E<n>), not a data sheet alone"))
            elif int(device, 16) in CODEC_TWI_ADDRESSES:
                why = check_codec_entry(int(register, 16), int(value, 16))
                if why:
                    findings.append(Finding("S4", path, number, why))
        elif not TRACE_SOURCE.match(source):
            findings.append(Finding("S4", path, number, "source is neither a trace (E<n>) nor the data sheet (DS ...)"))
        key = (device.upper(), register.upper(), value.upper())
        if key in seen:
            findings.append(Finding("S4", path, number, "duplicate entry"))
        seen.add(key)
    for device, number in command_devices.items():
        if device in register_write_devices:
            findings.append(Finding("S4", path, number,
                                    f"0x{device:02X} takes commands: a register write to it would be a command too"))
        if device not in status_read_devices():
            findings.append(Finding("S4", path, number, f"0x{device:02X} has commands but no status read"))
    return findings


def status_read_devices() -> set[int]:
    """The devices twi_reads.def gives a status read (S4: only they may take commands)."""
    path = ROOT / TWI_READS
    text = path.read_text() if path.is_file() else ""
    return {int(m[1], 16) for m in (STATUS_READ_ENTRY.match(l.strip()) for l in strip_comments(text).splitlines()) if m}


def check_reads(path: str, text: str) -> list[Finding]:
    findings: list[Finding] = []
    seen: set[tuple] = set()
    status_devices: set[int] = set()
    register_devices: dict[int, int] = {}
    for number, line in enumerate(strip_comments(text).splitlines(), 1):
        line = line.strip()
        if not line:
            continue
        status = STATUS_READ_ENTRY.match(line)
        if status:
            device, count, source = int(status[1], 16), int(status[2]), status[3]
            if not READ_SOURCE.match(source):
                findings.append(Finding("S4", path, number, "status read has no source (E<n>, E<n> pair or DS ...)"))
            if not 1 <= count <= 16:
                findings.append(Finding("S4", path, number, "a status read is 1 to 16 bytes"))
            if device > 0x77 or device < 0x08:
                findings.append(Finding("S4", path, number, "device is not a valid 7-bit address"))
            if ("status", device, count) in seen:
                findings.append(Finding("S4", path, number, "duplicate entry"))
            seen.add(("status", device, count))
            status_devices.add(device)
            continue
        match = READ_ENTRY.match(line)
        if not match:
            findings.append(Finding("S4", path, number, "not a well-formed JIM_TWI_READ entry"))
            continue
        device, register, count, source = int(match[1], 16), int(match[2], 16), int(match[3]), match[4]
        if not READ_SOURCE.match(source):
            findings.append(Finding("S4", path, number, "read has no source (E<n>, E<n> pair or DS ...)"))
        if count not in (1, 2):
            findings.append(Finding("S4", path, number, "a read is 1 or 2 bytes"))
        if device > 0x77 or device < 0x08:
            findings.append(Finding("S4", path, number, "device is not a valid 7-bit address"))
        if (device, register, count) in seen:
            findings.append(Finding("S4", path, number, "duplicate entry"))
        seen.add((device, register, count))
        register_devices.setdefault(device, number)
    for device in status_devices & set(register_devices):
        findings.append(Finding("S4", path, register_devices[device],
                                f"0x{device:02X} has a status read: a register byte to it would be a command"))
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


def check_build_file(path: str, text: str) -> list[Finding]:
    """S3: the NAND write driver linked only into an emulator image (jimos-emu-*) until the owner approves a unit."""
    findings: list[Finding] = []
    for number, line in enumerate(text.splitlines(), 1):
        if any(Path(f).name in line for f in NAND_DRIVER_FILES) and not NAND_WRITE_IMAGES.search(line):
            findings.append(Finding("S3", path, number, "the NAND write driver in an image that could reach a unit"))
    return findings


def check_file(path: str, data: bytes) -> list[Finding]:
    findings = check_any_file(path, data)
    if path.startswith("platform/") and Path(path).name == "CMakeLists.txt":
        findings += check_build_file(path, data.decode("utf-8", errors="replace"))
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
        ("S4", TWI_READS, b"JIM_TWI_READ(0x22, 0x12, 3, \"E33\")\n"),        # three bytes
        ("S4", TWI_READS, b"JIM_TWI_READ(0x22, 0x12, 2, \"guess\")\n"),      # no trace provenance
        ("S4", TWI_READS, b"JIM_TWI_READ(0x22, 0x12, 2)\n"),                  # malformed
        ("S4", TWI_READS, b"JIM_TWI_READ(0x05, 0x00, 1, \"E3\")\n"),         # not a 7-bit device address
        ("S4", TWI_READS, b"JIM_TWI_STATUS_READ(0x11, 17, \"E208\")\n"),    # a status read of 17 bytes
        ("S4", TWI_READS, b"JIM_TWI_STATUS_READ(0x11, 1, \"guess\")\n"),    # no source
        ("S4", TWI_READS, b"JIM_TWI_STATUS_READ(0x11, 1, \"E208\")\nJIM_TWI_READ(0x11, 0x00, 1, \"E208\")\n"),  # both
        ("S1", "core/x.c", b"#define OTP_CTL 0xFFC03600\n"),
        ("S1", "platform/op1/a.S", b"P0.H = 0xFFC0;\nP0.L = 0x3604;\n"),
        ("S1", "modules/e/e.c", b"void (*f)(void) = (void *)0xEF00001C;\n"),
        ("S3", "platform/op1/nand.c", b"*(volatile short *)0xFFC03700 = 1;\n"),
        ("S3", "platform/op1/src/nand_read.c", b"command(0x80);\n"),        # program, in read-only code
        ("S3", "platform/op1/src/nand_read.c", b"command(0x60u);\n"),       # erase
        ("S3", "platform/op1/src/nand_read.c", b"command(0xEF);\n"),        # SET FEATURES (internal ECC, OTP mode)
        ("S3", "platform/op1/src/nand_read.c", b"x = NFC_DATA_WR;\n"),       # the data-write register
        ("S3", "platform/op1/CMakeLists.txt", b"jim_op1_image(jimos-os SOURCES src/os_main.c src/nand_write.c)\n"),
        ("S4", "platform/op1/codec.c", b"x = TWI_MASTER_CTL;\n"),
        ("S4", TWI_ALLOWLIST, b"JIM_TWI_ALLOW(0x09, 0x02, 0x03, \"\")\n"),
        ("S4", TWI_ALLOWLIST, b"JIM_TWI_COMMAND(0x11, 2, \"E208\", 0x01, 0x50, 0x05)\n"),   # length wrong
        ("S4", TWI_ALLOWLIST, b"JIM_TWI_COMMAND_RANGE(0x11, 5, \"E213\", 4, 6400, 10800, 0x20, 0x00, 0x00, 0x00, 0x00)\n"),  # field past the end
        ("S4", TWI_ALLOWLIST, b"JIM_TWI_COMMAND_RANGE(0x11, 5, \"E213\", 2, 10800, 6400, 0x20, 0x00, 0x00, 0x00, 0x00)\n"),  # low > high
        ("S4", TWI_ALLOWLIST, b"JIM_TWI_COMMAND_RANGE(0x09, 5, \"E54\", 2, 0, 10, 0x20, 0x00, 0x00, 0x00, 0x00)\n"),        # power device
        ("S4", TWI_ALLOWLIST, b"JIM_TWI_COMMAND(0x11, 1, \"guess\", 0x10)\n"),            # no provenance
        ("S4", TWI_ALLOWLIST, b"JIM_TWI_COMMAND(0x09, 1, \"E54\", 0x10)\n"),              # a power device
        ("S4", TWI_ALLOWLIST, b"JIM_TWI_COMMAND(0x22, 1, \"E33\", 0x10)\n"),              # no status read
        ("S4", TWI_ALLOWLIST, b"JIM_TWI_COMMAND(0x11, 1, \"E208\", 0x10)\nJIM_TWI_ALLOW(0x11, 0x00, 0x01, \"E208\")\n"),
        ("S4", TWI_ALLOWLIST, b"JIM_TWI_ALLOW(0x09, 0x02, 0x03, \"DS BF52xC Rev.A p20\")\n"),
        ("S4", TWI_ALLOWLIST, b"JIM_TWI_ALLOW(0x58, 0x01, 0xC3, \"DS TPA2028D1 p20\")\n"),  # power device: data sheet alone
        ("S4", TWI_ALLOWLIST, b"JIM_TWI_ALLOW(0x20, 0x15, 0xFF, \"DS MCP23017 p12\")\n"),   # the panel supply expander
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
        ("S1", "core/x.c", b"#define X (*(volatile short *)0xFFC03600u)\n"),       # a suffix hides nothing
        ("S4", "platform/op1/codec.c", b"x = *(volatile short *)0xFFC01400UL;\n"),
        ("S11", "core/os/src/services.c", b"RTC_STAT = 0;\n"),                      # outside the driver
        ("S11", "platform/op1/src/os_main.c", b"x = *(volatile uint32_t *)0xFFC00300u;\n"),
        ("S11", "modules/clock/clock.c", b"*(volatile uint32_t *)0xFFC00300 = 0;\n"),
        ("S11", "platform/op1/a.S", b"P0.H = 0xFFC0;\nP0.L = 0x0304;\n"),
        ("S11", "platform/op1/src/rtc.c", b"#define RTC_ALARM (*(volatile uint32_t *)0xFFC00310u)\n"),
        ("S11", "platform/op1/src/rtc.c", b"RTC_SWCNT = 0;\n"),
        ("S11", "platform/op1/src/rtc.c", b"x = RTC_ICTL;\n"),
        ("S11", "platform/op1/src/rtc.c", b"*(volatile uint16_t *)0xFFC00304u = 0x8000u;\n"),
        ("S11", "platform/op1/src/rtc.c", b"RTC_PREN = 0;\n"),                      # the prescaler stopped
        ("S11", "platform/op1/src/rtc.c", b"RTC_PREN = on;\n"),
        ("S11", "platform/op1/src/rtc.c", b"RTC_PREN &= ~1u;\n"),
        ("S11", "platform/op1/src/rtc.c", b"RTC_ISTAT = 0x807Fu;\n"),               # a status flag cleared
        ("S11", "platform/op1/src/rtc.c", b"RTC_STAT |= 1u;\n"),
        ("S11", "platform/op1/src/rtc.c", b"RTC_STAT++;\n"),
        ("S11", "platform/op1/src/rtc.c", b"volatile uint32_t *p = &RTC_STAT;\n"),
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
        ("platform/op1/src/rtc.c", b"#define RTC_STAT (*(volatile uint32_t *)0xFFC00300u)\n"
                                   b"#define RTC_ISTAT (*(volatile uint16_t *)0xFFC00308u)\n"
                                   b"#define RTC_PREN (*(volatile uint16_t *)0xFFC00314u)\n"
                                   b"if (RTC_ISTAT & 0x4000u) {\n    return;\n}\nif (RTC_PREN == 0) {\n    RTC_PREN = 1u;\n}\n"
                                   b"RTC_STAT = days << 17 | hour << 12 | minute << 6 | second;\n"
                                   b"x = RTC_STAT >> 17;\nif (ready && RTC_PREN == 1) {\n}\n"),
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
