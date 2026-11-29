#!/usr/bin/env python3
"""Verify and unpack your own copy of the stock OP-1 firmware into local/.

JimOS never ships Teenage Engineering's files. Some workflows still need them
on your machine: the emulator boots TE-BOOT, and a future hardware package must
carry the stock te-boot.ldr byte for byte (SAFETY.md, rules S2 and S6). This
tool is the single place where stock files enter the project, and it only
accepts the exact release it knows.

usage:
  stock_fw.py extract PATH/TO/op1_246.op1     unpack into local/stock/246/
  stock_fw.py verify                           re-check the unpacked files

Run with `python3 -I` (the input is an untrusted download).
"""
from __future__ import annotations

import hashlib
import io
import lzma
import struct
import sys
import tarfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEST = ROOT / "local" / "stock" / "246"

# The only firmware release JimOS accepts, and the files it may unpack from it.
# Hashes are of the official TE release R246 (2022-11-09).
RELEASE_SHA256 = "c5315218f825f143b415ca554516541898abee843d3a236df0b54c04e1fb13a9"
MEMBERS_SHA256 = {
    "te-boot.ldr": "f6233b974bdb6c92f39e73401f206721924ef3ce52abd66b642a5350cebcad93",
    "OP1_vdk.ldr": "f79d299f6f9019c998013a4176223a6a1bc999a2d8c54451346861f6ea455c74",
}


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def fail(message: str) -> int:
    print(f"error: {message}", file=sys.stderr)
    return 1


def unpack_release(blob: bytes) -> dict[str, bytes]:
    """Container: little-endian CRC-32 of the rest, then LZMA-alone, then ustar."""
    (crc,) = struct.unpack_from("<I", blob)
    if zlib.crc32(blob[4:]) != crc:
        raise ValueError("container CRC-32 mismatch")
    tar_bytes = lzma.decompress(blob[4:], format=lzma.FORMAT_ALONE)
    found: dict[str, bytes] = {}
    with tarfile.open(fileobj=io.BytesIO(tar_bytes), mode="r:") as tar:
        for member in tar.getmembers():
            name = member.name.lstrip("./")
            if name in MEMBERS_SHA256 and member.isfile():
                handle = tar.extractfile(member)
                assert handle is not None
                found[name] = handle.read()
    return found


def cmd_extract(path: Path) -> int:
    blob = path.read_bytes()
    if sha256(blob) != RELEASE_SHA256:
        return fail(f"{path} is not the stock R246 release (sha256 mismatch)")
    files = unpack_release(blob)
    missing = set(MEMBERS_SHA256) - set(files)
    if missing:
        return fail(f"release is missing {sorted(missing)}")
    DEST.mkdir(parents=True, exist_ok=True)
    for name, data in files.items():
        if sha256(data) != MEMBERS_SHA256[name]:
            return fail(f"{name}: sha256 mismatch")
        (DEST / name).write_bytes(data)
        print(f"ok  {name}  {len(data)} bytes")
    print(f"unpacked to {DEST.relative_to(ROOT)}/ (git-ignored)")
    return 0


def cmd_verify() -> int:
    status = 0
    for name, digest in MEMBERS_SHA256.items():
        path = DEST / name
        if not path.is_file():
            print(f"missing  {name}")
            status = 1
        elif sha256(path.read_bytes()) != digest:
            print(f"CHANGED  {name}  (stock files must stay byte-identical)")
            status = 1
        else:
            print(f"ok       {name}")
    return status


def main(argv: list[str]) -> int:
    if len(argv) == 3 and argv[1] == "extract":
        return cmd_extract(Path(argv[2]))
    if len(argv) == 2 and argv[1] == "verify":
        return cmd_verify()
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
