#!/usr/bin/env python3
"""Read an op1emu I2C bus trace (patches/op1emu/0001-twi-bus-trace.patch).

usage:
  twi_trace.py summary TRACE        distinct register writes per device
  twi_trace.py verify TRACE         fail if any write is not in platform/op1/twi_allowlist.def

`verify` is the emulator half of SAFETY.md rule S4: every image we boot in
op1emu must produce a bus trace that the allowlist fully covers.

Trace lines: "<guest ns> W|R 0xAA bytes..." per moved chunk, "<guest ns> P 0xAA" at STOP.
A write transaction's first byte is the register; the rest are values written
to consecutive registers (MCP23017-style auto-increment is assumed).
"""
from __future__ import annotations

import re
import sys
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ALLOWLIST = ROOT / "platform" / "op1" / "twi_allowlist.def"
ENTRY = re.compile(r"JIM_TWI_ALLOW\(\s*0x([0-9A-Fa-f]{2})\s*,\s*0x([0-9A-Fa-f]{2})\s*,\s*0x([0-9A-Fa-f]{2})")

Write = tuple[int, int, int]  # device, register, value


def transactions(path: Path) -> list[tuple[str, int, list[int]]]:
    """Group chunks into (kind, device, bytes) transactions, ended by STOP or a direction change."""
    done: list[tuple[str, int, list[int]]] = []
    open_: dict[int, tuple[str, list[int]]] = {}
    for line in path.read_text().splitlines():
        fields = line.split()
        if len(fields) < 3:
            continue
        kind, device = fields[1], int(fields[2], 16)
        if kind == "P":
            if device in open_:
                done.append((open_[device][0], device, open_.pop(device)[1]))
            continue
        if device in open_ and open_[device][0] != kind:
            done.append((open_[device][0], device, open_.pop(device)[1]))
        open_.setdefault(device, (kind, []))[1].extend(int(b, 16) for b in fields[3:])
    done += [(kind, device, data) for device, (kind, data) in open_.items()]
    return done


def writes(path: Path) -> set[Write]:
    out: set[Write] = set()
    for kind, device, data in transactions(path):
        if kind == "W" and len(data) >= 2:
            register = data[0]
            for offset, value in enumerate(data[1:]):
                out.add((device, register + offset, value))
    return out


def allowlist() -> set[Write]:
    return {tuple(int(g, 16) for g in m.groups()) for m in ENTRY.finditer(ALLOWLIST.read_text())}  # type: ignore[misc]


COMMAND = re.compile(r'JIM_TWI_COMMAND\(\s*0x([0-9A-Fa-f]{2})\s*,\s*[0-9]+\s*,\s*"[^"]*"\s*((?:,\s*0x[0-9A-Fa-f]{2}\s*)+)\)')


RANGED = re.compile(r'JIM_TWI_COMMAND_RANGE\(\s*0x([0-9A-Fa-f]{2})\s*,\s*[0-9]+\s*,\s*"[^"]*"\s*,\s*([0-9]+)\s*,\s*([0-9]+)\s*,\s*([0-9]+)\s*((?:,\s*0x[0-9A-Fa-f]{2}\s*)+)\)')


def ranged_ok(device: int, data: tuple[int, ...]) -> bool:
    """A command matching a ranged entry: its fixed bytes equal, its field within the range."""
    for m in RANGED.finditer(ALLOWLIST.read_text()):
        listed = [int(b, 16) for b in re.findall(r"0x([0-9A-Fa-f]{2})", m[5])]
        at, low, high = int(m[2]), int(m[3]), int(m[4])
        if int(m[1], 16) != device or len(listed) != len(data):
            continue
        if all(data[i] == listed[i] for i in range(len(data)) if i not in (at, at + 1)) and \
                low <= (data[at] << 8 | data[at + 1]) <= high:
            return True
    return False


def commands() -> set[tuple[int, tuple[int, ...]]]:
    """SAFETY.md S4's commands: (device, the whole byte string)."""
    return {(int(m[1], 16), tuple(int(b, 16) for b in re.findall(r"0x([0-9A-Fa-f]{2})", m[2])))
            for m in COMMAND.finditer(ALLOWLIST.read_text())}


def main(argv: list[str]) -> int:
    if len(argv) != 3 or argv[1] not in ("summary", "verify"):
        print(__doc__, file=sys.stderr)
        return 2
    command, trace = argv[1], Path(argv[2])
    listed = commands()
    command_devices = {device for device, _ in listed} | {int(m[1], 16) for m in RANGED.finditer(ALLOWLIST.read_text())}
    sent = [(device, tuple(data)) for kind, device, data in transactions(trace) if kind == "W" and device in command_devices]
    seen = {w for w in writes(trace) if w[0] not in command_devices}
    if command == "summary":
        by_register: dict[tuple[int, int], set[int]] = defaultdict(set)
        for device, register, value in seen:
            by_register[(device, register)].add(value)
        for (device, register), values in sorted(by_register.items()):
            listed = " ".join(f"0x{v:02X}" for v in sorted(values))
            print(f"0x{device:02X} reg 0x{register:02X} <- {listed}")
    else:
        outside = sorted(seen - allowlist())
        for device, register, value in outside:
            print(f"NOT ALLOWED  device 0x{device:02X} reg 0x{register:02X} <- 0x{value:02X}")
        stray = sorted({c for c in sent if c not in listed and not ranged_ok(*c)})
        for device, data in stray:
            print(f"NOT ALLOWED  device 0x{device:02X} command " + " ".join(f"{b:02X}" for b in data))
        print(f"twi verify: {len(seen)} distinct writes, {len(set(sent))} commands, {len(outside) + len(stray)} outside")
        return 1 if outside or stray else 0
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
