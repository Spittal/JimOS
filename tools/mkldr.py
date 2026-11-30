#!/usr/bin/env python3
"""Blackfin BF52x LDR images: write one from an ELF, or check one.

usage:
  mkldr.py build <in.elf> <out.ldr>   one DXE: FIRST block, the ELF's loadable
                                      bytes, FILL blocks for zeroed memory, FINAL
  mkldr.py check <file.ldr>           headers, checksums and structure; prints a summary

The format (ADSP-BF52x hardware reference, boot ROM chapter; matched against the
stock images, every header of which XORs to zero): 16-byte block headers of
block code, target address, byte count, argument. The block code holds the DMA
code (bits 0-3), flags (bits 4-15), a header checksum (bits 16-23: the value
that makes the XOR of all 16 header bytes zero) and the signature 0xAD (bits
24-31). The FIRST block (with IGNORE) carries the start address and, in its
argument, the number of bytes to the next DXE.

Output goes only to the path given; this tool never writes to a device
(SAFETY.md S5). Images it builds are for the emulator until the emulator gate
exists. Standard library only.
"""
from __future__ import annotations

import struct
import sys

DMACODE_16BIT = 0x6  # what the stock images use (16-bit DMA from 16-bit memory)
FLAG_FILL = 0x0100
FLAG_CALLBACK = 0x0400
FLAG_INIT = 0x0800
FLAG_IGNORE = 0x1000
FLAG_INDIRECT = 0x2000
FLAG_FIRST = 0x4000
FLAG_FINAL = 0x8000
FLAG_NAMES = {0x0010: "safe", 0x0020: "aux", 0x0100: "fill", 0x0200: "quickboot", 0x0400: "callback",
              0x0800: "init", 0x1000: "ignore", 0x2000: "indirect", 0x4000: "first", 0x8000: "final"}
MAX_CHUNK = 0x8000  # split long sections; the stock images' largest block is under 64 KB


def header(flags: int, address: int, count: int, argument: int) -> bytes:
    code = 0xAD000000 | flags | DMACODE_16BIT
    raw = struct.pack("<IIII", code, address, count, argument)
    checksum = 0
    for byte in raw:
        checksum ^= byte
    code |= checksum << 16
    return struct.pack("<IIII", code, address, count, argument)


def load_segments(elf: bytes) -> tuple[int, list[tuple[int, bytes, int]]]:
    """Entry point and (address, file bytes, memory size) of each PT_LOAD segment."""
    if elf[:4] != b"\x7fELF" or elf[4] != 1 or elf[5] != 1:
        raise ValueError("not a 32-bit little-endian ELF")
    entry, phoff = struct.unpack_from("<II", elf, 0x18)
    phentsize, phnum = struct.unpack_from("<HH", elf, 0x2A)
    segments = []
    for i in range(phnum):
        p_type, p_offset, _vaddr, p_paddr, p_filesz, p_memsz = struct.unpack_from("<IIIIII", elf, phoff + i * phentsize)
        if p_type == 1 and p_memsz:
            segments.append((p_paddr, elf[p_offset:p_offset + p_filesz], p_memsz))
    return entry, sorted(segments)


def build(elf_path: str, out_path: str) -> None:
    entry, segments = load_segments(open(elf_path, "rb").read())
    body = bytearray()
    for address, data, memsz in segments:
        if not data:
            # A segment with no file bytes holds only NOLOAD sections: .sdram_bss, which crt0 zeroes, and
            # .persist, which must keep its contents across an image run from RAM (E45). No FILL block.
            continue
        data = bytes(data) + b"\0" * (-len(data) % 4)
        for start in range(0, len(data), MAX_CHUNK):
            chunk = data[start:start + MAX_CHUNK]
            body += header(0, address + start, len(chunk), 0) + chunk
        zeroed = memsz - len(data)
        if zeroed > 0:
            zeroed += -zeroed % 4
            body += header(FLAG_FILL, address + len(data), zeroed, 0)
    body += header(FLAG_FINAL, entry, 0, 0)
    image = header(FLAG_FIRST | FLAG_IGNORE, entry, 0, len(body)) + body
    with open(out_path, "wb") as f:
        f.write(image)
    print(f"{out_path}: entry 0x{entry:08X}, {len(segments)} segments, {len(image)} bytes")


def check(path: str) -> int:
    data = open(path, "rb").read()
    pos, blocks, problems = 0, 0, []
    dxe_end = None
    summary: dict[str, int] = {}
    while pos + 16 <= len(data):
        code, address, count, argument = struct.unpack_from("<IIII", data, pos)
        xor = 0
        for byte in data[pos:pos + 16]:
            xor ^= byte
        if code >> 24 != 0xAD:
            problems.append(f"0x{pos:x}: signature 0x{code >> 24:02X}, not 0xAD")
            break
        if xor:
            problems.append(f"0x{pos:x}: header checksum does not cancel")
        flags = code & 0xFFF0
        name = "+".join(n for bit, n in FLAG_NAMES.items() if flags & bit) or "data"
        summary[name] = summary.get(name, 0) + 1
        if flags & FLAG_FIRST:
            dxe_end = pos + 16 + argument
            print(f"0x{pos:06x} first: start 0x{address:08X}, next DXE at 0x{dxe_end:x}")
        elif flags & FLAG_FINAL:
            print(f"0x{pos:06x} final: 0x{address:08X}")
        blocks += 1
        pos += 16 + (0 if flags & FLAG_FILL else count)
    if pos != len(data):
        problems.append(f"blocks end at 0x{pos:x}, file is 0x{len(data):x} bytes")
    print(f"{path}: {blocks} blocks, " + ", ".join(f"{n} {k}" for k, n in sorted(summary.items())))
    for problem in problems:
        print("PROBLEM " + problem)
    return 1 if problems else 0


def main(argv: list[str]) -> int:
    if len(argv) == 4 and argv[1] == "build":
        build(argv[2], argv[3])
        return 0
    if len(argv) == 3 and argv[1] == "check":
        return check(argv[2])
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
