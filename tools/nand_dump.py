#!/usr/bin/env python3
"""The stock storage area (NAND blocks 132-4095, the YAFFS2) read from a unit running jimos-os-nandread from RAM
(M7 storage stage 2, docs/plans/m7-full-hardware.md). Reads only: vendor request 13 (os_main.c), served by the
read-only NAND driver. The output holds the owner's data (tapes, albums): it goes under local/ and is never committed.

usage:
  nand_dump.py spare OUT.bin [--blocks A-B] [--target device|emu] [--port N]
        the 64 spare bytes of every page of blocks A-B (default 132-4095), page after page; resumes an OUT.bin
        cut short (it appends from where it stopped)
  nand_dump.py pages OUT.bin BLOCK:PAGE... [--target device|emu] [--port N]
        whole pages (2048 + 64 bytes each), in the order given
  nand_dump.py full OUT.bin [--blocks A-B] [--target device|emu] [--port N]
        every written page of blocks A-B (default 132-4095): records of block (u32), page (u32), then 2048 + 64
        bytes; erased pages and retired blocks skipped. Resumes an OUT.bin cut short. A copy of the whole stock area
        before JimOS first writes there (M7 stage 5)
"""
from __future__ import annotations

import importlib.util
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
REQUEST, PAGES, PAGE, SPARE = 13, 64, 2048, 64


def jimos():
    spec = importlib.util.spec_from_file_location("jimos", ROOT / "tools" / "jimos.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def read_at(read, block: int, page: int, column: int, n: int) -> bytes:
    data = b""
    while len(data) < n:
        part = read(REQUEST, ((block * PAGES + page) << 12) | (column + len(data)))
        if not part:
            raise OSError(f"empty reply at block {block} page {page} column {column + len(data)}")
        data += part
    return data[:n]


def under_local(out: Path) -> None:
    if (ROOT / "local") not in out.resolve().parents:
        sys.exit(f"nand_dump: {out}: the dump holds the owner's data; write it under local/")


def main(argv: list[str]) -> int:
    if len(argv) < 3 or argv[1] not in ("spare", "pages", "full"):
        print(__doc__)
        return 2
    j = jimos()
    out = Path(argv[2])
    under_local(out)
    rest = argv[3:]
    if argv[1] == "spare":
        first, last = (int(x) for x in j.option(rest, "--blocks", "132-4095").split("-"))
        if not 132 <= first <= last <= 4095:
            sys.exit("nand_dump: blocks within 132-4095")
        read, _ = j.connect("nand dump", rest)
        total = (last - first + 1) * PAGES
        done = out.stat().st_size // SPARE if out.exists() else 0
        started, at_start = time.monotonic(), done
        with out.open("ab") as f:
            f.truncate(done * SPARE)
            while done < total:
                block, page = first + done // PAGES, done % PAGES
                f.write(read_at(read, block, page, PAGE, SPARE))
                done += 1
                if done % (PAGES * 16) == 0 or done == total:
                    f.flush()
                    rate = (done - at_start) / max(time.monotonic() - started, 1e-6)
                    print(f"  block {block}: {done}/{total} pages, {rate:.0f} pages/s", flush=True)
        print(f"nand_dump: {out}: blocks {first}-{last}, {total * SPARE} bytes")
        return 0
    if argv[1] == "full":
        first, last = (int(x) for x in j.option(rest, "--blocks", "132-4095").split("-"))
        if not 132 <= first <= last <= 4095:
            sys.exit("nand_dump: blocks within 132-4095")
        read, _ = j.connect("nand dump", rest)
        record = 8 + PAGE + SPARE
        start_block, start_page = first, 0
        if out.exists() and out.stat().st_size >= record:
            size = out.stat().st_size // record * record
            with out.open("rb") as f:
                f.seek(size - record)
                last_rec = f.read(8)
            b, pg = int.from_bytes(last_rec[:4], "little"), int.from_bytes(last_rec[4:], "little")
            start_block, start_page = (b, pg + 1) if pg + 1 < PAGES else (b + 1, 0)
            with out.open("ab") as f:
                f.truncate(size)
        started, pages = time.monotonic(), 0
        with out.open("ab") as f:
            for block in range(start_block, last + 1):
                for page in range(start_page if block == start_block else 0, PAGES):
                    spare = read_at(read, block, page, PAGE, SPARE)
                    if page == 0 and spare[0] != 0xFF:
                        break  # retired
                    if spare == b"\xff" * SPARE:
                        continue
                    f.write(block.to_bytes(4, "little") + page.to_bytes(4, "little")
                            + read_at(read, block, page, 0, PAGE) + spare)
                    pages += 1
                if block % 64 == 0:
                    f.flush()
                    print(f"  block {block}: {pages} pages, {pages / max(time.monotonic() - started, 1e-6):.0f}/s",
                          flush=True)
        print(f"nand_dump: {out}: blocks {start_block}-{last}, {pages} pages this run")
        return 0
    pages = [tuple(int(x) for x in p.split(":")) for p in j.positional(rest)]
    read, _ = j.connect("nand dump", rest)
    with out.open("wb") as f:
        for block, page in pages:
            f.write(read_at(read, block, page, 0, PAGE + SPARE))
    print(f"nand_dump: {out}: {len(pages)} pages")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
