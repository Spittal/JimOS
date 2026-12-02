#!/usr/bin/env python3
"""The emulator gate's checks and record (SAFETY.md S2, S5; run by scripts/emu-gate.sh).

usage:
  emu_gate.py nand <before.img> <after.img> <package.op1>
        after TE-BOOT's installer ran in op1emu: NAND blocks 0-3 (TE-BOOT) byte-identical,
        data and spare bytes; the package's image from block 4, byte for byte; the rest of
        the 128 blocks the installer erases, erased
  emu_gate.py record <package.op1> <run dir> <check>...
        write build/gate/<package sha256>.json: a passing record for that exact package,
        with the checks the script ran (each "name=ok") and what they ran on

Reads op1emu NAND images (262,144 pages of 2048 bytes, then their 64-byte spare
areas: tools/emu_nand_boot.py has the layout); writes only the record. Standard
library only.
"""
from __future__ import annotations

import datetime
import hashlib
import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import mkpkg  # noqa: E402
from emu_nand_boot import IMAGE_SIZE, OOB_AREA, OOB_SIZE as SPARE, PAGE_SIZE as PAGE  # noqa: E402
from emu_nand_boot import PAGES_PER_BLOCK as PER_BLOCK  # noqa: E402

BLOCK = PAGE * PER_BLOCK
TE_BOOT_BLOCKS = 4
APP_FIRST, APP_BLOCKS = 4, 128  # the installer erases blocks 4-131 (E15)


def load(path: str) -> tuple[bytes, bytes]:
    data = Path(path).read_bytes()
    if len(data) != IMAGE_SIZE:
        sys.exit(f"{path}: not an op1emu NAND image")
    return data[:OOB_AREA], data[OOB_AREA:]


def nand(before: str, after: str, package: str) -> int:
    _, image = mkpkg.check(package)
    b_data, b_spare = load(before)
    a_data, a_spare = load(after)
    problems = []
    end = TE_BOOT_BLOCKS * BLOCK
    spare_end = TE_BOOT_BLOCKS * PER_BLOCK * SPARE
    if b_data[:end] != a_data[:end] or b_spare[:spare_end] != a_spare[:spare_end]:
        changed = sorted({p // PER_BLOCK for p in range(TE_BOOT_BLOCKS * PER_BLOCK)
                          if b_data[p * PAGE:(p + 1) * PAGE] != a_data[p * PAGE:(p + 1) * PAGE]
                          or b_spare[p * SPARE:(p + 1) * SPARE] != a_spare[p * SPARE:(p + 1) * SPARE]})
        problems.append(f"TE-BOOT's blocks changed: {changed or 'spare bytes'}")
    start = APP_FIRST * BLOCK
    if a_data[start:start + len(image)] != image:
        problems.append("block 4 on does not hold the image byte for byte")
    used = -(-len(image) // BLOCK)
    for block in range(APP_FIRST + used, APP_FIRST + APP_BLOCKS):
        if a_data[block * BLOCK:(block + 1) * BLOCK].count(0xFF) != BLOCK:
            problems.append(f"block {block} not erased")
            break
    for problem in problems:
        print("PROBLEM " + problem)
    print(f"nand: TE-BOOT blocks 0-3 {'unchanged' if not problems or 'TE-BOOT' not in problems[0] else 'CHANGED'}; "
          f"image {len(image)} bytes in {used} block(s) from block 4; "
          f"{'ok' if not problems else f'{len(problems)} problems'}")
    return 1 if problems else 0


def git_head(path: Path) -> str:
    result = subprocess.run(["git", "-C", str(path), "rev-parse", "HEAD"], capture_output=True, text=True)
    return result.stdout.strip() or "unknown"


def digest(paths: list[Path]) -> str:
    h = hashlib.sha256()
    for p in paths:
        h.update(p.name.encode() + b"\0" + p.read_bytes())
    return h.hexdigest()


def run_path(run: str) -> str:
    """The run directory, relative to the checkout if it is inside it. In a worktree (docs/parallel.md) local/ is a
    link to the main checkout's, so the run is named through the link, not resolved out of the checkout."""
    path = Path(run).absolute()
    try:
        return str(path.relative_to(ROOT))
    except ValueError:
        return str(path.resolve())


def record(package: str, run: str, checks: list[str]) -> int:
    blob, image = mkpkg.check(package)
    if not checks or any(not c.endswith("=ok") for c in checks):
        sys.exit(f"not every check passed: {checks}")
    out = mkpkg.GATE / f"{mkpkg.sha256(blob)}.json"
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps({
        "result": "pass",
        "confirmed_variant": next((c.split("=")[0][len("confirmed-"):] for c in checks
                                   if c.startswith("confirmed-")), None),
        "diagnostic": any(c.startswith("diagnostic-") for c in checks),  # SAFETY.md S8, E73: never released
        "package": Path(package).name,
        "package_sha256": mkpkg.sha256(blob),
        "image_sha256": mkpkg.sha256(image),
        "date": datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="seconds"),
        "checks": checks,
        "run": run_path(run),
        "te_boot_sha256": mkpkg.sha256((ROOT / "local/stock/246/te-boot.ldr").read_bytes()),
        "op1emu_commit": git_head(ROOT / ".cache/op1emu"),
        "op1emu_patches_sha256": digest(sorted((ROOT / "patches/op1emu").glob("*.patch"))),
        "jimos_commit": git_head(ROOT),
    }, indent=2) + "\n")
    print(f"gate record: {out.relative_to(ROOT)}")
    return 0


def main(argv: list[str]) -> int:
    try:
        if len(argv) == 5 and argv[1] == "nand":
            return nand(*argv[2:])
        if len(argv) >= 5 and argv[1] == "record":
            return record(argv[2], argv[3], argv[4:])
    except mkpkg.Refused as error:
        print(f"REFUSED: {error}", file=sys.stderr)
        return 1
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
