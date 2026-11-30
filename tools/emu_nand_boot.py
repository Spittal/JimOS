#!/usr/bin/env python3
"""Write a boot area that the BF52x boot ROM reads into an op1emu NAND image.

usage:
  emu_nand_boot.py install <nand.img> <file.ldr> [block]
                                  write the LDR from page 0 of the block (default 0)
  emu_nand_boot.py check <nand.img> [pages] [block]
                                  verify the stored ECC of that many pages (default 64)

For the emulator only (experiment E6): op1emu runs ADI's real BF526 boot ROM
when it is started with no LDR argument, and the ROM then loads the program
from NAND. Writing the stock te-boot.ldr this way lets TE-BOOT start as on the
hardware instead of through op1emu's host-side loader.

Where TE's boot stream goes (E6): the stock te-boot.ldr at block 0. Its first
DXE is an INIT routine that, run by the boot ROM, either lets the ROM go on
with TE-BOOT (the rest of the same stream) or points it at block 4, where the
application is expected (`install nand.img app.ldr 4`). Which one it picks
depends on the OTP key pages and the COM key; see the experiment log.

The boot area format, read from the boot ROM (docs/experiments/README.md, E6):
- the LDR stream starts at page 0, byte 0 of a block and runs on through
  consecutive pages (the ROM skips a block whose OOB byte 63 is not 0xFF in
  page 0 or page 1, so every block written here keeps byte 63 erased);
- each 2048-byte page is read as eight 256-byte chunks, each checked against a
  22-bit ECC stored in the OOB as a little-endian word at offset 8*i (bits 0-10
  are the NFC's ECC0, bits 11-21 its ECC1); the rest of the OOB stays 0xFF.
The ECC computed here is op1emu's model of the NFC's ECC (src/cpu/nand.cpp),
which is what the emulated ROM compares with. Whether it matches the silicon's
NFC bit for bit has not been checked: these images are for the emulator only.

The image file is op1emu's MT29F4G08 layout: 262,144 pages of 2048 bytes, then
262,144 OOB records of 64 bytes. This tool writes only to the image path given,
which must already be a regular file of exactly that size (op1emu's
tools/provision_nand.py makes one); it never writes to a device (SAFETY.md S5).
Standard library only.
"""
from __future__ import annotations

import os
import stat
import struct
import sys

PAGE_SIZE = 2048
OOB_SIZE = 64
PAGES_PER_BLOCK = 64
TOTAL_PAGES = 4096 * PAGES_PER_BLOCK
OOB_AREA = TOTAL_PAGES * PAGE_SIZE
IMAGE_SIZE = OOB_AREA + TOTAL_PAGES * OOB_SIZE
CHUNK = 256
ECC_STRIDE = 8          # OOB bytes between the chunks' ECC words (ROM: page size >> 6, << 1, >> 3)
BAD_BLOCK_BYTE = 63     # ROM: the last OOB byte of pages 0 and 1 must be 0xFF
BOOT_AREA_BLOCKS = 132  # the YAFFS2 file system starts at block 132


def _parity_tables() -> list[int]:
    return [bin(b).count("1") & 1 for b in range(256)]


_PARITY = _parity_tables()


def ecc256(chunk: bytes) -> int:
    """22-bit ECC of a 256-byte chunk: (ECC1 << 11) | ECC0, as op1emu's NFC computes it."""
    assert len(chunk) == CHUNK
    col = [0] * 6  # p1, p1', p2, p2', p4, p4'
    lp = [0] * 8
    lpp = [0] * 8
    for pos, d in enumerate(chunk):
        col[0] ^= _PARITY[d & 0xAA]
        col[1] ^= _PARITY[d & 0x55]
        col[2] ^= _PARITY[d & 0xCC]
        col[3] ^= _PARITY[d & 0x33]
        col[4] ^= _PARITY[d & 0xF0]
        col[5] ^= _PARITY[d & 0x0F]
        par = _PARITY[d]
        if par:
            for bit in range(8):
                if pos >> bit & 1:
                    lp[bit] ^= 1
                else:
                    lpp[bit] ^= 1
    ecc0 = col[0] | col[2] << 1 | col[4] << 2
    ecc1 = col[1] | col[3] << 1 | col[5] << 2
    for bit in range(8):
        ecc0 |= lp[bit] << (3 + bit)
        ecc1 |= lpp[bit] << (3 + bit)
    return ecc1 << 11 | ecc0


def page_oob(data: bytes) -> bytes:
    """OOB record for one boot-area page: the eight chunk ECC words, the rest erased."""
    oob = bytearray(b"\xff" * OOB_SIZE)
    for i in range(PAGE_SIZE // CHUNK):
        # Bits 22-31 stay erased, as TE-BOOT's own boot-block writer leaves them (E15).
        word = 0xFFC00000 | ecc256(data[i * CHUNK:(i + 1) * CHUNK])
        struct.pack_into("<I", oob, i * ECC_STRIDE, word)
    assert oob[BAD_BLOCK_BYTE] == 0xFF
    return bytes(oob)


def _open_image(path: str, mode: str):
    info = os.stat(path)
    if not stat.S_ISREG(info.st_mode) or info.st_size != IMAGE_SIZE:
        raise SystemExit(f"{path}: not an op1emu NAND image file ({IMAGE_SIZE} bytes)")
    return open(path, mode)


def install(image: str, ldr: str, block: int = 0) -> int:
    with open(ldr, "rb") as f:
        payload = f.read()
    pages = -(-len(payload) // PAGE_SIZE)
    first = block * PAGES_PER_BLOCK
    if not payload or not 0 <= block < BOOT_AREA_BLOCKS or \
            first + pages > BOOT_AREA_BLOCKS * PAGES_PER_BLOCK:
        raise SystemExit(f"{ldr}: empty, or does not fit in the boot area from block {block}")
    payload += b"\xff" * (pages * PAGE_SIZE - len(payload))
    # One blank page more, with a valid ECC (E43): the ROM may read past the stream's end, and an erased page's
    # OOB (all 0xFF) is not the ECC of its all-0xFF data. Without it, a boot stream ending just past the 7th
    # 256-byte chunk of its last page hung the emulated boot ROM.
    if first + pages < BOOT_AREA_BLOCKS * PAGES_PER_BLOCK:
        payload += b"\xff" * PAGE_SIZE
    with _open_image(image, "r+b") as f:
        for i in range(len(payload) // PAGE_SIZE):
            data = payload[i * PAGE_SIZE:(i + 1) * PAGE_SIZE]
            f.seek((first + i) * PAGE_SIZE)
            f.write(data)
            f.seek(OOB_AREA + (first + i) * OOB_SIZE)
            f.write(page_oob(data))
    return pages


def check(image: str, pages: int, block: int = 0) -> int:
    bad = 0
    with _open_image(image, "rb") as f:
        for page in range(block * PAGES_PER_BLOCK, block * PAGES_PER_BLOCK + pages):
            f.seek(page * PAGE_SIZE)
            data = f.read(PAGE_SIZE)
            f.seek(OOB_AREA + page * OOB_SIZE)
            if f.read(OOB_SIZE) != page_oob(data):
                print(f"page {page}: OOB does not hold the expected ECC")
                bad += 1
    return bad


def main(argv: list[str]) -> int:
    if len(argv) in (3, 4) and argv[0] == "install":
        block = int(argv[3]) if len(argv) == 4 else 0
        pages = install(argv[1], argv[2], block)
        print(f"boot area: {argv[2].rsplit('/', 1)[-1]}, {pages} pages from block {block}, with ECC")
        return 0
    if len(argv) in (2, 3, 4) and argv[0] == "check":
        pages = int(argv[2]) if len(argv) >= 3 else PAGES_PER_BLOCK
        block = int(argv[3]) if len(argv) == 4 else 0
        bad = check(argv[1], pages, block)
        print(f"{pages} pages checked, {bad} mismatched")
        return 1 if bad else 0
    print(__doc__.split("\n\n")[1], file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
