#!/usr/bin/env bash
# M6 stage 2 (E113): the NAND write path in op1emu, never on a unit.
#
#   scripts/emu-nand-write.sh [image.ldr]   default: build/bfin-sim/platform/op1/jimos-emu-nandwrite.ldr
#
# Lays out an emulated NAND as a unit's (TE-BOOT at block 0, the image at block 4, the stock YAFFS2 from block
# 132), boots it with the boot ROM and TE-BOOT (the panel variant a, so frames come), with the NAND writable
# (--nand-rw on a copy), then compares the NAND before and after, data and spare: any change outside blocks 80-131
# (JimOS's region, docs/plans/m6-storage.md) fails. The image draws its own checks (nand_emu_write.c).
# Results in local/emu-runs/nandw-<timestamp>/.
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/emu-lib.sh"
IMAGE="$(cd "$(dirname "${1:-$ROOT/build/bfin-sim/platform/op1/jimos-emu-nandwrite.ldr}")" && pwd)/$(basename "${1:-jimos-emu-nandwrite.ldr}")"
emu_need mkyaffs2
python3 -I "$ROOT/tools/mkldr.py" check "$IMAGE" >/dev/null

RUN="$ROOT/local/emu-runs/nandw-$(date +%Y%m%d-%H%M%S)"
emu_dir "$RUN"
mkdir "$RUN/fs-root"
echo placeholder > "$RUN/fs-root/keep.txt"
emu_nand "$RUN" nand.img >/dev/null
python3 -I "$ROOT/tools/emu_nand_boot.py" install "$RUN/nand.img" "$TEBOOT" 0 >/dev/null
python3 -I "$ROOT/tools/emu_nand_boot.py" install "$RUN/nand.img" "$IMAGE" 4 >/dev/null
# A checkpoint's block for the image to erase (M7, E122): block 3000's page 0 tagged sequence 0x21.
python3 -I - "$RUN/nand.img" <<'EOF'
import sys
PAGE, SPARE, PAGES, BLOCKS = 2048, 64, 64, 4096
with open(sys.argv[1], "r+b") as f:
    f.seek(3000 * PAGES * PAGE); f.write(bytes(range(256)) * 8)
    f.seek(PAGE * PAGES * BLOCKS + 3000 * PAGES * SPARE); f.write(b"\xff" * 4 + (0x21).to_bytes(4, "little") + b"\0" * 24 + b"\xff" * 32)
    # block 3100: page 0 JimOS's (marked), page 1 TE's (not), both well-formed (E124): never erasable
    def ecc_other(t):
        par = lambda v: bin(v).count("1") & 1
        x = lp = lpp = 0
        for i, b in enumerate(t):
            x ^= b
            if par(b): lp ^= i; lpp ^= (~i) & 0xffffffff
        col = sum(par(x & m) << k for k, m in enumerate((0x55, 0xAA, 0x33, 0xCC, 0x0F, 0xF0)))
        return bytes([col, 0xff, 0xff, 0xff]) + lp.to_bytes(4, "little") + lpp.to_bytes(4, "little")
    for page, head in ((0, b"\xffJIM"), (1, b"\xff" * 4)):
        tags = (0x777).to_bytes(4, "little") + (0x500).to_bytes(4, "little") + (page + 1).to_bytes(4, "little") + (2048).to_bytes(4, "little")
        f.seek(PAGE * PAGES * BLOCKS + (3100 * PAGES + page) * SPARE)
        f.write(head + tags + ecc_other(tags) + bytes(32))  # data 0xFF: its Hamming ECC is 0
EOF
cp "$RUN/nand.img" "$RUN/before.img"
printf 'wait-frames 1 60000\nwait %s\nscreenshot result.ppm\nquit\n' "${JIM_NAND_WAIT_MS:-3000}" > "$RUN/script.txt"
(cd "$RUN" && OP1EMU_PANEL=a OP1EMU_CODEC_READ= OP1EMU_OTP_FAKE_KEY=1 OP1EMU_NAND_TRACE=nand.trace "$EMU" nand.img \
  --nand-rw --headless --deterministic --input-script script.txt > run.log 2>&1) || echo "emulator exit status $?"
command -v sips >/dev/null && [[ -s "$RUN/result.ppm" ]] && sips -s format png "$RUN/result.ppm" --out "$RUN/result.png" >/dev/null
python3 -I - "$RUN/before.img" "$RUN/nand.img" <<'EOF'
import sys
PAGE, SPARE, PAGES, BLOCKS = 2048, 64, 64, 4096
before, after = open(sys.argv[1], "rb"), open(sys.argv[2], "rb")
changed = []
for b in range(BLOCKS):
    differs = False
    for area, size in ((0, PAGE), (PAGE * PAGES * BLOCKS, SPARE)):
        start = area + b * PAGES * size
        before.seek(start); after.seek(start)
        differs |= before.read(PAGES * size) != after.read(PAGES * size)
    if differs:
        changed.append(b)
def free_or_checkpoint(b):  # in the stock storage area (M7): erased before, or the checkpoint's
    if b < 132:
        return False
    before.seek(PAGE * PAGES * BLOCKS + b * PAGES * SPARE); s0 = before.read(SPARE)
    return s0 == b"\xff" * SPARE or s0[4:8] == (0x21).to_bytes(4, "little")
outside = [b for b in changed if not 80 <= b <= 131 and not free_or_checkpoint(b)]
print("blocks changed:", changed)
print("outside 80-131 and not free or a checkpoint:", outside if outside else "none")
sys.exit(1 if outside else 0)
EOF
# Then TE-BOOT's own installer on the NAND JimOS wrote (the owner: never compromise TE-BOOT's ability to flash):
# it must install a package (default: the latest release) and the gate's NAND check must hold: blocks 0-3 identical,
# the image from block 4, the rest to 131 erased (JimOS's blocks included).
PKG="${JIM_NAND_PKG:-$(ls -t "$ROOT"/build/release/SOUND*.OP1 | head -1)}"
cp "$RUN/nand.img" "$RUN/written.img"
printf 'wait 8000\nquit\n' > "$RUN/install.txt"
(cd "$RUN" && OP1EMU_UPLOAD_PACKAGE="$PKG" OP1EMU_UPLOAD_FORCE=0 "$EMU" nand.img "$TEBOOT" --headless --deterministic \
  --input-script install.txt > install.log 2>&1) || true
grep -q 'upload hook: installer returned 1' "$RUN/install.log" || { echo "FAILED: TE-BOOT's installer, after JimOS wrote"; exit 1; }
echo "TE-BOOT's installer after JimOS's writes: returned 1 ($(basename "$PKG"))"
python3 -I "$ROOT/tools/emu_gate.py" nand "$RUN/written.img" "$RUN/nand.img" "$PKG" || { echo "FAILED: the NAND after the install"; exit 1; }
rm -f "$RUN/before.img" "$RUN/nand.img" "$RUN/written.img"
echo "results: ${RUN#"$ROOT"/}"
