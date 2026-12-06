"""The unit's fast memory budget (docs/memory.md): each L1 bank's use from the image's sections, and a failure when one
has less than its floor left, so the margin is seen shrinking before it is gone. It also says what grew: the symbols
new or larger in a bank since this worktree's last check (a snapshot beside the image), so whoever added to L1 sees it
when they do. New files' code and constants land in L1 unless op1.ld sends them to SDRAM (docs/memory.md, "Where your
code lands").

Usage: python3 -I tools/check_l1.py build/bfin-sim/platform/op1/jimos-os.elf
"""

import json
import subprocess
import sys
from pathlib import Path

OBJDUMP = Path(".cache/toolchain/bfin/bin/bfin-elf-objdump")
NM = Path(".cache/toolchain/bfin/bin/bfin-elf-nm")

# Each bank's addresses (op1.ld, MEMORY), for the symbols in it.
RANGES = {
    "code (L1 instruction)": (0xFFA00000, 0xFFA0C000),
    "A (data, bss)": (0xFF800000, 0xFF804000),
    "A2 (core state, module memory)": (0xFF804000, 0xFF808000),
    "B (constants, buffers)": (0xFF900000, 0xFF904000),
    "B2 (screen strip)": (0xFF904000, 0xFF908000),
}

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


def symbols(elf):
    """Each bank's symbols and their sizes (same-named statics summed)."""
    out = subprocess.run([str(NM), "-S", elf], capture_output=True, text=True, check=True).stdout
    banks = {name: {} for name in RANGES}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) != 4:
            continue
        at, size, name = int(parts[0], 16), int(parts[1], 16), parts[3]
        for bank, (lo, hi) in RANGES.items():
            if lo <= at < hi:
                banks[bank][name] = banks[bank].get(name, 0) + size
    return banks


def report_growth(elf):
    """What is new or larger in each bank since the last check here; the snapshot is then this image's."""
    now = symbols(elf)
    snapshot = Path(elf).with_suffix(".l1.json")
    if snapshot.is_file():
        before = json.loads(snapshot.read_text())
        for bank, names in now.items():
            was = before.get(bank, {})
            grown = sorted(((size - was.get(name, 0), name) for name, size in names.items() if size > was.get(name, 0)),
                           reverse=True)
            total = sum(names.values()) - sum(was.values())
            if grown and total > 0:
                listed = ", ".join(f"{name.lstrip('_')} +{delta}" for delta, name in grown[:6])
                more = f", and {len(grown) - 6} more" if len(grown) > 6 else ""
                print(f"  L1 grew: {bank}: +{total} bytes since the last check here: {listed}{more}")
                print("           read on every sample? If not, send it to SDRAM (docs/memory.md, \"Where your code lands\")")
    snapshot.write_text(json.dumps(now))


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
    report_growth(sys.argv[1])
    if short:
        print(f"L1: under {FLOOR} bytes free in: {', '.join(short)} (docs/memory.md: move something out first)")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
