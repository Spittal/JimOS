#!/usr/bin/env bash
# E134: the NAND write driver's suite (platform/op1/src/nand_write.c, SAFETY.md S3) in op1emu, never on a unit.
#
#   scripts/emu-nand-write.sh [image.ldr]   default: build/bfin-sim/platform/op1/jimos-emu-nandwrite.ldr
#
# Lays out an emulated NAND as a unit's (TE-BOOT at block 0, the image at block 4, a YAFFS2 from block 132), marks
# block 4000 bad on page 0 and 4001 on page 1, boots it with the boot ROM and TE-BOOT (the panel variant a, so frames
# come) with the NAND writable, and checks:
#   - the image's own checks on its screen (nand_emu_write.c): every line green, none red;
#   - the NAND before and after, data and spare: only blocks 4002-4006 and 4024 changed: 4002's 64 pages as the suite wrote
#     them, 4003's page 0, 4004's bad-block marks (spare byte 0 of pages 0 and 1 00h), E378's pages in 4005, 4006 and
#     4024; blocks 0-131 untouched;
#   - then TE-BOOT's own installer over that NAND installs a package (default: the newest release) and the gate's NAND
#     check holds (blocks 0-3 identical, the image from block 4).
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
python3 -I - "$RUN/nand.img" <<'EOF'
import sys
PAGE, SPARE, PAGES, BLOCKS = 2048, 64, 64, 4096
with open(sys.argv[1], "r+b") as f:
    for block, page in ((4000, 0), (4001, 1)):  # bad blocks: the mark at the first spare byte (datasheet p. 107)
        f.seek(PAGE * PAGES * BLOCKS + (block * PAGES + page) * SPARE); f.write(b"\x00")
EOF
cp "$RUN/nand.img" "$RUN/before.img"
printf 'wait-frames 1 60000\nwait %s\nscreenshot result.ppm\nquit\n' "${JIM_NAND_WAIT_MS:-3000}" > "$RUN/script.txt"
(cd "$RUN" && OP1EMU_PANEL=a OP1EMU_CODEC_READ= OP1EMU_OTP_FAKE_KEY=1 OP1EMU_NAND_TRACE=nand.trace "$EMU" nand.img \
  --nand-rw --headless --deterministic --input-script script.txt > run.log 2>&1) || echo "emulator exit status $?"
command -v sips >/dev/null && [[ -s "$RUN/result.ppm" ]] && sips -s format png "$RUN/result.ppm" --out "$RUN/result.png" >/dev/null
python3 -I - "$RUN/result.ppm" "$RUN/before.img" "$RUN/nand.img" <<'EOF'
import sys
PAGE, SPARE, PAGES, BLOCKS = 2048, 64, 64, 4096
data = open(sys.argv[1], "rb").read()
head = data.split(b"\n", 3)
pixels = head[3]
red = sum(1 for i in range(0, len(pixels) - 2, 3) if pixels[i] > 150 and pixels[i + 1] < 80 and pixels[i + 2] < 80)
green = sum(1 for i in range(0, len(pixels) - 2, 3) if pixels[i] < 80 and pixels[i + 1] > 150 and pixels[i + 2] < 80)
print(f"screen: {green} green pixels, {red} red")
ok = red == 0 and green > 1000
before, after = open(sys.argv[2], "rb"), open(sys.argv[3], "rb")
def block(f, b):
    f.seek(b * PAGES * PAGE); d = f.read(PAGES * PAGE)
    f.seek(PAGE * PAGES * BLOCKS + b * PAGES * SPARE); return d + f.read(PAGES * SPARE)
changed = [b for b in range(BLOCKS) if block(before, b) != block(after, b)]
print("blocks changed:", changed)
ok &= changed == [4002, 4003, 4004, 4005, 4006, 4007, 4024]
after.seek(PAGE * PAGES * BLOCKS + 4004 * PAGES * SPARE); s = after.read(2 * SPARE)
ok &= s[0] == 0 and s[SPARE] == 0
sys.exit(0 if ok else 1)
EOF
echo "the suite: every check green, only blocks 4002-4007 and 4024 changed"
# Then TE-BOOT's own installer on the NAND JimOS's driver wrote: it must install a package and the gate's NAND check
# must hold (blocks 0-3 identical, the image from block 4, the rest to 131 erased).
PKG="${JIM_NAND_PKG:-$(ls -t "$ROOT"/build/release/SOUND*.OP1 | head -1)}"
cp "$RUN/nand.img" "$RUN/written.img"
printf 'wait 45000\nquit\n' > "$RUN/install.txt"
(cd "$RUN" && OP1EMU_UPLOAD_PACKAGE="$PKG" OP1EMU_UPLOAD_FORCE=0 "$EMU" nand.img "$TEBOOT" --headless --deterministic \
  --input-script install.txt > install.log 2>&1) || true
grep -q 'upload hook: installer returned 1' "$RUN/install.log" || { echo "FAILED: TE-BOOT's installer, after JimOS wrote"; exit 1; }
echo "TE-BOOT's installer after JimOS's writes: returned 1 ($(basename "$PKG"))"
python3 -I "$ROOT/tools/emu_gate.py" nand "$RUN/written.img" "$RUN/nand.img" "$PKG" || { echo "FAILED: the NAND after the install"; exit 1; }
rm -f "$RUN/before.img" "$RUN/nand.img" "$RUN/written.img"
echo "results: ${RUN#"$ROOT"/}"
