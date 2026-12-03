#!/usr/bin/env bash
# M7 storage stage 4 (E121): JimOS's YAFFS2 writer judged by TE's own code, in op1emu, never on a unit.
#
#   scripts/emu-yaffs-write.sh
#
# The base: a NAND laid out as a unit's whose YAFFS2 TE-BOOT's own installer has written (SOUND15 installed: TE's
# summaries and its checkpoint). On copies of it, jimos-yaffs (platform/host/yaffs_main.c, the writer in
# platform/op1/src/yaffs_write.c) writes, then:
#   A  JimOS removes TE's /OP1_vdk.ldr and writes another image there, files under /jimos, and /samsung.dat: TE-BOOT
#      opens /yaffs2/samsung.dat at every start (E118) and, finding it, drives the panel flipped: its menu must
#      differ from the base's (TE's own YAFFS2 found and opened a file JimOS wrote). Emulator only: on a unit JimOS
#      writes only under /jimos;
#   A2 JimOS removes /samsung.dat again and collects its garbage (its dead blocks erased): TE-BOOT's menu must be the
#      base's (TE honours JimOS's removal, and the erased blocks bring nothing back);
#   B  over A2's NAND, TE-BOOT may only write its checkpoint into erased pages and erase blocks holding nothing live
#      (its garbage collection: E121 saw it erase the deleted /OP1_vdk.ldr's and /samsung.dat's blocks); every live
#      file must read the same after as before, and no block may be retired;
#   C  TE-BOOT's installer over A2's NAND must install SOUND15 (returning 1); then /OP1_vdk.ldr must equal the
#      package's image (TE removed JimOS's) and JimOS's /jimos files must be intact;
#   D  a power cut at points through a write (JIMOS_YAFFS_CUT): TE-BOOT's menu must come up over each, and JimOS's
#      reader must mount it.
# Results in local/emu-runs/yaffsw-<timestamp>/.
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/emu-lib.sh"
emu_need mkyaffs2
Y="$ROOT/build/host/platform/host/jimos-yaffs"
PKG="$ROOT/build/release/SOUND15.OP1"
APP="$ROOT/build/bfin-sim/platform/op1/jimos-os.ldr"
[[ -x "$Y" && -f "$PKG" && -f "$APP" ]] || { echo "needs jimos-yaffs, $PKG and $APP built" >&2; exit 1; }
RUN="$ROOT/local/emu-runs/yaffsw-$(date +%Y%m%d-%H%M%S)"
emu_dir "$RUN"
cd "$RUN"
fail() { echo "FAILED: $*"; exit 1; }
python3 -I -c "
import importlib.util, sys
s = importlib.util.spec_from_file_location('m', '$ROOT/tools/mkpkg.py'); m = importlib.util.module_from_spec(s)
s.loader.exec_module(m); open('pkg.ldr', 'wb').write(m.check('$PKG')[1])"

# The base: mkyaffs2's filesystem, TE-BOOT at block 0, then TE-BOOT's installer writing SOUND15.
mkdir fs-root
echo placeholder > fs-root/keep.txt
emu_nand "$RUN" base.img >/dev/null
python3 -I "$ROOT/tools/emu_nand_boot.py" install base.img "$TEBOOT" 0 >/dev/null
printf 'wait 8000\nquit\n' > install.txt
install() { OP1EMU_UPLOAD_PACKAGE="$PKG" OP1EMU_UPLOAD_FORCE=0 "$EMU" "$1" "$TEBOOT" --headless --deterministic \
  --input-script install.txt > "$2" 2>&1 || true; grep -q 'upload hook: installer returned 1' "$2"; }
install base.img base-install.log || fail "TE-BOOT's installer on the base"
"$Y" base.img stat > base-stat.txt
grep -q " checkpoint" base-stat.txt
echo "base: $(head -1 base-stat.txt)"

# TE-BOOT with COM held: its menu, as a screenshot. $1 the NAND (changed: TE writes its checkpoint).
printf 'wait-frames 1 300000\nwait 8000\nscreenshot menu.ppm\nquit\n' > menu.txt
menu() { local dir="$1"; mkdir -p "$dir"; ln -sf ../gui "$dir/gui"
  (cd "$dir" && OP1EMU_PANEL= OP1EMU_CODEC_READ=97 "$EMU" "../$2" "$TEBOOT" --te-boot --nand-rw --headless \
    --deterministic --input-script ../menu.txt > run.log 2>&1) || true
  [[ -s "$dir/menu.ppm" ]]; }
cp base.img base-menu.img
menu m-base base-menu.img || fail "TE-BOOT's menu over the base"

# The menu's title and items (rows 0-69; the id line below them varies from run to run) as over the base?
same_menu() { python3 -I - "$1" "$2" <<'EOF'
import sys
def rows(path):
    data = open(path, "rb").read()
    head = data.split(b"\n", 3)
    width = int(head[1].split()[0])
    return head[3][:width * 3 * 70]
sys.exit(0 if rows(sys.argv[1]) == rows(sys.argv[2]) else 1)
EOF
}

# A: JimOS writes, samsung.dat included.
cp base.img a.img
"$Y" a.img rm /OP1_vdk.ldr || fail "A: rm"
"$Y" a.img put / OP1_vdk.ldr "$APP" || fail "A: put the image"
"$Y" a.img mkdir / jimos || fail "A: mkdir"
head -c 300000 /dev/urandom > sample.bin
"$Y" a.img put /jimos sample.bin sample.bin || fail "A: put a sample"
"$Y" a.img put /jimos preset.jsnd "$ROOT/README.md" || fail "A: put a small file"
printf 'abcd' > samsung.dat
"$Y" a.img put / samsung.dat samsung.dat || fail "A: put samsung.dat"
"$Y" a.img cat /jimos/sample.bin | cmp - sample.bin || fail "A: read back"
"$Y" a.img stat > a-stat.txt
echo "A, written: $(head -1 a-stat.txt)"
cp a.img a-menu.img
menu m-a a-menu.img || fail "A: no menu"
same_menu m-a/menu.ppm m-base/menu.ppm && fail "A: TE-BOOT didn't find JimOS's samsung.dat"
echo "A: TE-BOOT found and opened /samsung.dat as JimOS wrote it (its panel flipped)"
cp a.img a2.img
"$Y" a2.img rm /samsung.dat || fail "A2: rm"
"$Y" a2.img gc | sed 's/^/A2: /' || fail "A2: gc"
"$Y" a2.img cat /jimos/sample.bin | cmp - sample.bin || fail "A2: the sample after gc"
cp a2.img a2-menu.img
menu m-a2 a2-menu.img || fail "A2: no menu"
same_menu m-a2/menu.ppm m-base/menu.ppm || fail "A2: TE-BOOT still sees the removed samsung.dat"
echo "A2: JimOS removed /samsung.dat: TE-BOOT's menu as over the base"

# B: over A2's NAND (a2-menu.img after TE-BOOT ran): only checkpoint pages written, only whole blocks erased...
python3 -I - a2.img a2-menu.img <<'EOF' || fail "B: TE-BOOT changed more than its checkpoint and its garbage"
import sys
PAGE, SPARE, PAGES, BLOCKS = 2048, 64, 64, 4096
a, b = open(sys.argv[1], "rb"), open(sys.argv[2], "rb")
def page(f, blk, pg):
    f.seek((blk * PAGES + pg) * PAGE); d = f.read(PAGE)
    f.seek(PAGE * PAGES * BLOCKS + (blk * PAGES + pg) * SPARE); return d + f.read(SPARE)
checkpoint, erased = [], []
for blk in range(BLOCKS):
    before = [page(a, blk, p) for p in range(PAGES)]
    after = [page(b, blk, p) for p in range(PAGES)]
    if before == after:
        continue
    if after[0][PAGE] != 0xFF:
        print("block", blk, "retired"); sys.exit(1)
    if all(x == b"\xff" * (PAGE + SPARE) for x in after):
        erased.append(blk)
    elif all(y == b"\xff" * (PAGE + SPARE) or y[PAGE + 4:PAGE + 8] == (0x21).to_bytes(4, "little") for y in after):
        checkpoint.append(blk) # erased, then its checkpoint written
    else:
        print("block", blk, "changed otherwise"); sys.exit(1)
print("B: TE-BOOT erased", erased, "and wrote its checkpoint in", checkpoint)
EOF
# ... and every live file the same.
"$Y" a2.img tree > b-before.txt
"$Y" a2-menu.img tree > b-after.txt
cmp -s b-before.txt b-after.txt || fail "B: the tree changed"
while read -r line; do
  path="${line%  *}"
  [[ "$line" == */ ]] && continue
  cmp -s <("$Y" a2.img cat "$path") <("$Y" a2-menu.img cat "$path") || fail "B: $path changed"
done < b-before.txt
echo "B: every live file reads the same after TE-BOOT's start ($(wc -l < b-before.txt | tr -d ' ') entries)"

# C: TE-BOOT's installer over A2's NAND.
cp a2.img c.img
install c.img c-install.log || fail "C: the installer"
"$Y" c.img cat /OP1_vdk.ldr | cmp - pkg.ldr || fail "C: /OP1_vdk.ldr isn't the package's"
"$Y" c.img cat /jimos/sample.bin | cmp - sample.bin || fail "C: JimOS's sample lost"
"$Y" c.img cat /jimos/preset.jsnd | cmp - "$ROOT/README.md" || fail "C: JimOS's preset lost"
echo "C: TE-BOOT's installer replaced JimOS's /OP1_vdk.ldr; JimOS's files intact"

# D: power cuts through a 300 KB file's writing (about 150 flash operations).
for cut in 0 1 2 3 40 75 76 77 148 149 150 151 152 153 154 155 156 157 158 400; do
  cp base.img d.img
  JIMOS_YAFFS_CUT=$cut "$Y" d.img put / cut.bin sample.bin 2>/dev/null && done_=1 || done_=0
  "$Y" d.img stat > /dev/null || fail "D: cut $cut: JimOS can't mount it"
  size=$("$Y" d.img ls / | sed -n 's/^cut.bin  //p')
  [[ -z "$size" || "$size" == 0 || ( "$size" == 300000 && $done_ == 1 ) ]] || fail "D: cut $cut: cut.bin has $size bytes"
  [[ $done_ == 0 ]] || "$Y" d.img cat /cut.bin | cmp -s - sample.bin || fail "D: cut $cut: cut.bin isn't whole"
  menu "m-d$cut" d.img || fail "D: cut $cut: no menu"
  same_menu "m-d$cut/menu.ppm" m-base/menu.ppm || fail "D: cut $cut: the menu differs"
  "$Y" d.img cat /OP1_vdk.ldr | cmp -s - pkg.ldr || fail "D: cut $cut: TE's /OP1_vdk.ldr changed"
  echo "D: cut after $cut operations: cut.bin ${size:-absent}${size:+ bytes}; TE-BOOT's menu as over the base"
done
rm -f base-menu.img a-menu.img a2-menu.img d.img
echo "results: ${RUN#"$ROOT"/}"
