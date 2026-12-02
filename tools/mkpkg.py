#!/usr/bin/env python3
"""Package a JimOS application image for TE-BOOT's upload mode (SAFETY.md S2, S5).

usage:
  mkpkg.py build <image.ldr> <out.op1>  make a package; out must be under build/
  mkpkg.py check <package.op1>          verify a package against every S2 rule; print its hashes
  mkpkg.py release <package.op1>        check it, require a passing emulator gate record for its exact
                                        SHA-256 (scripts/emu-gate.sh), and copy it to build/release/

The format TE-BOOT v2.30's installer reads (experiment E15): a CRC-32 of the
rest, little-endian, then LZMA-alone, then a GNU tar. Every member is
unpacked into the OP-1's filesystem; TE-BOOT then writes `OP1_vdk.ldr` from
NAND block 4, and rewrites itself (blocks 0-3) if `te-boot.ldr` is present.

A JimOS package holds exactly one member, `OP1_vdk.ldr`, our plaintext LDR,
so TE-BOOT's updater never runs. The rules (S2), refused otherwise:
- no member but `OP1_vdk.ldr`: never `te-boot.ldr`, never a directory;
- the image a well-formed LDR (tools/mkldr.py check) of at most 8 MiB, with
  no block flagged callback, indirect or init: TE-BOOT's INIT XTEA-decrypts
  callback|indirect blocks with the unit's OTP key (boot-chain.md), and a
  plaintext image must never take that path;
- the package under 15 MiB (TE-BOOT skips larger files);
- the name a plain 8.3 name ending `.OP1`, upper case, starting with a
  letter or digit, without `FRC`, `RBT` or `KEY`.

This tool writes only under the repository's build/ directory. It never
writes to a device: copying a released package to the OP-1's upload disk is
done by hand, after the first-flash checklist (S7). Standard library only.
"""
from __future__ import annotations

import contextlib
import hashlib
import io
import json
import lzma
import re
import shutil
import struct
import sys
import tarfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"
GATE = BUILD / "gate"
RELEASE = BUILD / "release"
MEMBER = "OP1_vdk.ldr"
MAX_IMAGE = 8 << 20
MAX_PACKAGE = 0xF00000  # TE-BOOT skips a file of 15 MiB or more (E15)
NAME = re.compile(r"^[A-Z0-9][A-Z0-9-]{0,7}\.OP1$")
FORBIDDEN_IN_NAME = ("FRC", "RBT", "KEY")
# TE's own packages' LZMA properties (E15): lc 3, lp 0, pb 2, 8 MiB dictionary.
FILTERS = [{"id": lzma.FILTER_LZMA1, "preset": 9, "lc": 3, "lp": 0, "pb": 2, "dict_size": 1 << 23}]

sys.path.insert(0, str(ROOT / "tools"))
import mkldr  # noqa: E402


class Refused(Exception):
    pass


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def check_name(path: Path) -> None:
    name = path.name
    if not NAME.match(name):
        raise Refused(f"{name}: not a plain upper-case 8.3 name ending .OP1")
    if any(word in name for word in FORBIDDEN_IN_NAME):
        raise Refused(f"{name}: contains FRC, RBT or KEY, which TE-BOOT acts on")


def under_build(path: Path) -> Path:
    path = path.resolve()
    if BUILD.resolve() not in path.parents:
        raise Refused(f"{path}: packages are written only under {BUILD}")
    return path


def check_image(image: bytes, label: str) -> None:
    if len(image) > MAX_IMAGE:
        raise Refused(f"{label}: {len(image)} bytes, over 8 MiB")
    tmp = BUILD / "mkpkg-check.ldr"
    BUILD.mkdir(exist_ok=True)
    tmp.write_bytes(image)
    try:
        with contextlib.redirect_stdout(io.StringIO()):
            bad = mkldr.check(str(tmp)) != 0
        if bad:
            raise Refused(f"{label}: not a well-formed LDR")
    finally:
        tmp.unlink()
    forbidden = mkldr.FLAG_CALLBACK | mkldr.FLAG_INDIRECT | mkldr.FLAG_INIT
    pos = 0
    while pos + 16 <= len(image):
        code, _, count, _ = struct.unpack_from("<IIII", image, pos)
        if code & forbidden:
            raise Refused(f"{label}: block at 0x{pos:x} flagged callback, indirect or init")
        pos += 16 + (0 if code & mkldr.FLAG_FILL else count)


def container(blob: bytes) -> bytes:
    """The tar inside TE's container (E15; tools/stock_fw.py reads TE's own package with this too)."""
    if len(blob) < 4 or struct.unpack("<I", blob[:4])[0] != zlib.crc32(blob[4:]):
        raise Refused("CRC-32 does not match")
    try:
        return lzma.decompress(blob[4:], format=lzma.FORMAT_ALONE)
    except lzma.LZMAError as error:
        raise Refused(f"not LZMA-alone: {error}") from None


def unpack(blob: bytes) -> bytes:
    """The image inside a package, after checking everything TE-BOOT's installer would see."""
    if len(blob) >= MAX_PACKAGE:
        raise Refused(f"package is {len(blob)} bytes; TE-BOOT skips 15 MiB or more")
    tar = container(blob)
    if len(tar) < 512 or tar[257:263] != b"ustar ":
        raise Refused("not a GNU tar (TE-BOOT requires the 'ustar ' magic)")
    with tarfile.open(fileobj=io.BytesIO(tar), mode="r:") as archive:
        members = archive.getmembers()
        names = [m.name for m in members]
        if names != [MEMBER] or not members[0].isreg():
            raise Refused(f"members {names}: a JimOS package holds exactly one file, {MEMBER}")
        return archive.extractfile(members[0]).read()


def build(image_path: str, out_path: str) -> int:
    out = under_build(Path(out_path))
    check_name(out)
    image = Path(image_path).read_bytes()
    check_image(image, image_path)
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w", format=tarfile.GNU_FORMAT) as archive:
        info = tarfile.TarInfo(MEMBER)
        info.size = len(image)
        info.mode = 0o666
        archive.addfile(info, io.BytesIO(image))
    compressed = lzma.compress(buf.getvalue(), format=lzma.FORMAT_ALONE, filters=FILTERS)
    blob = struct.pack("<I", zlib.crc32(compressed)) + compressed
    if unpack(blob) != image:
        raise Refused("the package does not unpack to the image")
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(blob)
    print(f"{out.relative_to(ROOT)}: {len(blob)} bytes, image {len(image)} bytes")
    print(f"package sha256 {sha256(blob)}")
    print(f"image sha256   {sha256(image)}")
    print("not for hardware until scripts/emu-gate.sh passes and mkpkg.py release copies it")
    return 0


def check(path: str) -> tuple[bytes, bytes]:
    package = Path(path)
    check_name(package)
    blob = package.read_bytes()
    image = unpack(blob)
    check_image(image, f"{package.name}:{MEMBER}")
    return blob, image


def gate_record(blob: bytes, image: bytes) -> dict:
    path = GATE / f"{sha256(blob)}.json"
    if not path.is_file():
        raise Refused(f"no emulator gate record for this package ({path.relative_to(ROOT)}): "
                      "run scripts/emu-gate.sh on it (SAFETY.md S5)")
    record = json.loads(path.read_text())
    if record.get("result") != "pass" or record.get("package_sha256") != sha256(blob) \
            or record.get("image_sha256") != sha256(image):
        raise Refused(f"{path.relative_to(ROOT)} is not a passing gate record for this package")
    return record


def release(path: str) -> int:
    blob, image = check(path)
    record = gate_record(blob, image)
    if record.get("diagnostic") or any(c.startswith("diagnostic-") for c in record.get("checks", [])):
        raise Refused("gated as a diagnostic (SAFETY.md S8, E73): run from RAM only, never released")
    RELEASE.mkdir(parents=True, exist_ok=True)
    out = RELEASE / Path(path).name
    shutil.copyfile(path, out)
    if sha256(out.read_bytes()) != sha256(blob):
        raise Refused("copy differs")
    print(f"{out.relative_to(ROOT)}: gate passed {record.get('date')}, package sha256 {sha256(blob)}")
    if record.get("confirmed_variant"):
        print(f"FOR A UNIT WHOSE OWNER CONFIRMED PANEL VARIANT {record['confirmed_variant']} ONLY (SAFETY.md S8)")
    return 0


def main(argv: list[str]) -> int:
    try:
        if len(argv) == 4 and argv[1] == "build":
            return build(argv[2], argv[3])
        if len(argv) == 3 and argv[1] == "check":
            blob, image = check(argv[2])
            print(f"{Path(argv[2]).name}: ok, {len(blob)} bytes, one member {MEMBER} of {len(image)} bytes")
            print(f"package sha256 {sha256(blob)}")
            print(f"image sha256   {sha256(image)}")
            return 0
        if len(argv) == 3 and argv[1] == "release":
            return release(argv[2])
    except Refused as error:
        print(f"REFUSED: {error}", file=sys.stderr)
        return 1
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
