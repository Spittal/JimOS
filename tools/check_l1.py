"""The unit's fast memory budget (docs/memory.md): each L1 bank's use from the image's sections, and a failure when one
has less than its floor left, so the margin is seen shrinking before it is gone.

Usage: python3 -I tools/check_l1.py build/bfin-sim/platform/op1/jimos-os.elf
"""

import subprocess
import sys
from pathlib import Path

OBJDUMP = Path(".cache/toolchain/bfin/bin/bfin-elf-objdump")

# Each bank: its size and the sections op1.ld places in it (platform/op1/op1.ld, MEMORY).
BANKS = {
    "code (L1 instruction)": (48 * 1024, [".text"]),
    "A (data, bss)": (16 * 1024, [".data", ".bss"]),
    "A2 (core state, module memory)": (16 * 1024, [".l1a_hi", ".sdram_bss"]),
    "B (constants, buffers)": (16 * 1024, [".rodata", ".l1b"]),
    "B2 (screen strip)": (16 * 1024, [".l1b_hi"]),
}
FLOOR = 256  # bytes every bank keeps free: below it, something must move out first


def sections(elf):
    out = subprocess.run([str(OBJDUMP), "-h", elf], capture_output=True, text=True, check=True).stdout
    sizes = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 6 and parts[0].isdigit():
            sizes[parts[1]] = int(parts[2], 16)
    return sizes


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    sizes = sections(sys.argv[1])
    short = []
    for name, (size, names) in BANKS.items():
        used = sum(sizes.get(n, 0) for n in names)
        free = size - used
        print(f"  {name:32} {used:6} of {size} bytes, {free:6} free")
        if free < FLOOR:
            short.append(name)
    if short:
        print(f"L1: under {FLOOR} bytes free in: {', '.join(short)} (docs/memory.md: move something out first)")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
