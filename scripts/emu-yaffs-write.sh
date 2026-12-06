#!/usr/bin/env bash
# E134 (ADR 0011, SAFETY.md S3): TE-BOOT over a drive JimOS's filesystem has written, in op1emu, never on a unit.
#
#   scripts/emu-yaffs-write.sh [PACKAGE.OP1]     default: the newest build/release/SOUND*.OP1
#
# The base: a NAND laid out as a unit's whose YAFFS2 TE-BOOT's own installer has written (the package installed: TE's
# summaries, its checkpoint). On copies of it, jimos-yaffs (platform/host/yaffs_main.c: platform/op1/src/yaffs_fs.c,
# the unit's code) writes as the unit would, then:
#   A  JimOS writes: files whole (a 300 KB sample, a small preset, rewritten twice), a 3 MB file streamed, a removal,
#      disk mode's renames (a file, a file over another, a folder moved) and a folder made, then garbage collection; TE-BOOT's files refused (/samsung.dat written, /OP1_vdk.ldr removed: both refused);
#   B  TE-BOOT with COM held over A's drive: its menu comes up as over the base; it changes only its checkpoint and
#      blocks holding nothing live (its own garbage collection); every file reads the same after (JimOS's mount);
#   C  TE-BOOT's installer over A's drive installs the package (returning 1): blocks 0-3 unchanged and the image at
#      block 4 (the gate's NAND check); /OP1_vdk.ldr is the package's; JimOS's files intact;
#   D  JimOS mounts after C, writes again (dropping TE-BOOT's new checkpoint) and collects; TE-BOOT's menu as before;
#   E  power cuts through a rewrite of the preset and a new file: JimOS mounts each (the preset old or new, never
#      part), TE-BOOT's menu comes up over each, and its installer over one cut in the middle of a page's writing.
# Results in local/emu-runs/yaffsw-<timestamp>/.
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/emu-lib.sh"
emu_need mkyaffs2
Y="$ROOT/build/host/platform/host/jimos-yaffs"
PKG="${1:-$(ls -t "$ROOT"/build/release/SOUND*.OP1 | head -1)}"
[[ -x "$Y" && -f "$PKG" ]] || { echo "needs jimos-yaffs (cmake --build --preset host) and $PKG" >&2; exit 1; }
RUN="$ROOT/local/emu-runs/yaffsw-$(date +%Y%m%d-%H%M%S)"
emu_dir "$RUN"
cd "$RUN"
fail() { echo "FAILED: $*"; exit 1; }
python3 -I -c "
import importlib.util, sys
s = importlib.util.spec_from_file_location('m', '$ROOT/tools/mkpkg.py'); m = importlib.util.module_from_spec(s)
s.loader.exec_module(m); open('pkg.ldr', 'wb').write(m.check('$PKG')[1])"

# The base: mkyaffs2's filesystem, TE-BOOT at block 0, then TE-BOOT's installer writing the package.
mkdir fs-root
echo placeholder > fs-root/keep.txt
emu_nand "$RUN" base.img >/dev/null
python3 -I "$ROOT/tools/emu_nand_boot.py" install base.img "$TEBOOT" 0 >/dev/null
printf 'wait 45000\nquit\n' > install.txt
install() { cp "$1" "$1.before"
  OP1EMU_UPLOAD_PACKAGE="$PKG" OP1EMU_UPLOAD_FORCE=0 "$EMU" "$1" "$TEBOOT" --headless --deterministic \
    --input-script install.txt > "$2" 2>&1 || true
  grep -q 'upload hook: installer returned 1' "$2" && python3 -I "$ROOT/tools/emu_gate.py" nand "$1.before" "$1" "$PKG" \
    > /dev/null; local r=$?; rm -f "$1.before"; return $r; }
install base.img base-install.log || fail "TE-BOOT's installer on the base"
"$Y" base.img stat > base-stat.txt
grep -q " 0 checkpoint" base-stat.txt && fail "the base has no checkpoint of TE-BOOT's"
echo "base: $(head -1 base-stat.txt)"

# TE-BOOT with COM held: its menu, as a screenshot. $1 a directory, $2 the NAND (changed: TE writes its checkpoint).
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
# Every file the same in two images (JimOS's mount of each).
same_files() { "$Y" "$1" tree > "$1.tree"; "$Y" "$2" tree > "$2.tree"
  cmp -s "$1.tree" "$2.tree" || return 1
  while read -r line; do
    [[ "$line" == */ ]] && continue
    path="${line%  *}"
    cmp -s <("$Y" "$1" cat "$path") <("$Y" "$2" cat "$path") || return 1
  done < "$1.tree"; }

# A: JimOS writes.
cp base.img a.img
head -c 300000 /dev/urandom > sample.wav
head -c 3000000 /dev/urandom > long.wav
printf 'preset one' > p1; printf 'preset two, longer' > p2; printf 'preset three' > p3
"$Y" a.img put samples/sample.wav sample.wav || fail "A: put a sample"
"$Y" a.img put sounds/synth/org.jimos.gears/p.jsnd p1 || fail "A: put a preset"
"$Y" a.img put sounds/synth/org.jimos.gears/p.jsnd p2 || fail "A: rewrite it"
"$Y" a.img put sounds/synth/org.jimos.gears/p.jsnd p3 || fail "A: rewrite it again"
"$Y" a.img put album/recording.wav long.wav || fail "A: stream a big file"
"$Y" a.img put album/gone.wav p1 && "$Y" a.img rm album/gone.wav || fail "A: a removal"
"$Y" a.img put user/a.bin p1 && "$Y" a.img put user/b.bin p2 || fail "A: two files to rename"
"$Y" a.img mv user/a.bin user/renamed.bin || fail "A: a rename (disk mode's)"
"$Y" a.img mv user/renamed.bin user/b.bin || fail "A: a rename over a file"
"$Y" a.img mv user moved/user || fail "A: a folder moved"
"$Y" a.img mkdir empty/folder || fail "A: a folder made"
"$Y" a.img mv OP1_vdk.ldr x.ldr 2>/dev/null && fail "A: /OP1_vdk.ldr renamed"
"$Y" a.img put samsung.dat p1 2>/dev/null && fail "A: /samsung.dat written"
"$Y" a.img rm OP1_vdk.ldr 2>/dev/null && fail "A: /OP1_vdk.ldr removed"
"$Y" a.img gc | sed 's/^/A: /' || fail "A: gc"
"$Y" a.img cat samples/sample.wav | cmp - sample.wav || fail "A: the sample"
"$Y" a.img cat album/recording.wav | cmp - long.wav || fail "A: the streamed file"
"$Y" a.img cat sounds/synth/org.jimos.gears/p.jsnd | cmp - p3 || fail "A: the preset"
"$Y" a.img cat moved/user/b.bin | cmp - p1 || fail "A: the renamed file"
"$Y" a.img cat user/b.bin >/dev/null 2>&1 && fail "A: the moved folder's old place"
"$Y" a.img cat OP1_vdk.ldr | cmp - pkg.ldr || fail "A: TE-BOOT's /OP1_vdk.ldr changed"
"$Y" a.img stat > a-stat.txt
grep -q " 0 checkpoint" a-stat.txt || fail "A: TE-BOOT's checkpoint not dropped before JimOS wrote"
python3 -I - base.img a.img <<'EOF' || fail "A: blocks 0-131 changed"
import sys
a, b = open(sys.argv[1], "rb"), open(sys.argv[2], "rb")
PAGE, SPARE, PAGES, BLOCKS = 2048, 64, 64, 4096
for f in (a, b):
    f.seek(0)
same = a.read(132 * PAGES * PAGE) == b.read(132 * PAGES * PAGE)
a.seek(BLOCKS * PAGES * PAGE); b.seek(BLOCKS * PAGES * PAGE)
sys.exit(0 if same and a.read(132 * PAGES * SPARE) == b.read(132 * PAGES * SPARE) else 1)
EOF
echo "A: JimOS wrote, streamed, removed, collected; TE-BOOT's files refused; blocks 0-131 untouched: $(head -1 a-stat.txt)"

# B: TE-BOOT's start over A's drive.
cp a.img a-menu.img
menu m-a a-menu.img || fail "B: no menu"
same_menu m-a/menu.ppm m-base/menu.ppm || fail "B: TE-BOOT's menu differs from the base's"
python3 -I - a.img a-menu.img <<'EOF' || fail "B: TE-BOOT changed more than its checkpoint and its garbage"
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
        checkpoint.append(blk)
    else:
        print("block", blk, "changed otherwise"); sys.exit(1)
print("B: TE-BOOT erased", erased, "and wrote its checkpoint in", checkpoint)
EOF
same_files a.img a-menu.img || fail "B: a file reads differently after TE-BOOT's start"
echo "B: TE-BOOT's menu as over the base; every file the same after its start ($(wc -l < a.img.tree | tr -d ' ') entries)"

# C: TE-BOOT's installer over A's drive (TE-BOOT's start having written its checkpoint: as on a unit).
cp a-menu.img c.img
install c.img c-install.log || fail "C: the installer, or the gate's NAND check after it"
"$Y" c.img cat OP1_vdk.ldr | cmp - pkg.ldr || fail "C: /OP1_vdk.ldr isn't the package's"
"$Y" c.img cat samples/sample.wav | cmp - sample.wav || fail "C: JimOS's sample lost"
"$Y" c.img cat album/recording.wav | cmp - long.wav || fail "C: JimOS's streamed file lost"
"$Y" c.img cat sounds/synth/org.jimos.gears/p.jsnd | cmp - p3 || fail "C: JimOS's preset lost"
echo "C: TE-BOOT's installer installed $(basename "$PKG") over JimOS's drive: blocks 0-3 unchanged; JimOS's files intact"

# D: JimOS after the install: mounts, writes, collects; TE-BOOT's menu again.
cp c.img d.img
"$Y" d.img put samples/after.wav p2 || fail "D: a write after the install"
"$Y" d.img gc > /dev/null || fail "D: gc"
"$Y" d.img cat samples/sample.wav | cmp - sample.wav || fail "D: the sample"
cp d.img d-menu.img
menu m-d d-menu.img || fail "D: no menu"
same_menu m-d/menu.ppm m-base/menu.ppm || fail "D: TE-BOOT's menu differs"
echo "D: JimOS wrote and collected after the install; TE-BOOT's menu as over the base"

# E: power cuts through a rewrite and a new file.
for cut in 0 1 2 3 4 5 6 7 8 9 10 12 15 20 30 40 60 80; do
  cp a.img e.img
  JIMOS_YAFFS_CUT=$cut "$Y" e.img put sounds/synth/org.jimos.gears/p.jsnd p1 2>/dev/null &&
    JIMOS_YAFFS_CUT=$cut "$Y" e.img put samples/cut.wav sample.wav 2>/dev/null && whole=1 || whole=0
  "$Y" e.img stat > /dev/null || fail "E: cut $cut: JimOS can't mount it"
  got="$("$Y" e.img cat sounds/synth/org.jimos.gears/p.jsnd)"
  [[ "$got" == "preset one" || "$got" == "preset three" ]] || fail "E: cut $cut: the preset is '$got'"
  "$Y" e.img cat samples/cut.wav 2>/dev/null | cmp -s - sample.wav || [[ $whole == 0 ]] || fail "E: cut $cut: cut.wav"
  "$Y" e.img cat samples/sample.wav | cmp -s - sample.wav || fail "E: cut $cut: the sample"
  menu "m-e$cut" e.img || fail "E: cut $cut: no menu"
  same_menu "m-e$cut/menu.ppm" m-base/menu.ppm || fail "E: cut $cut: TE-BOOT's menu differs"
  if [[ $cut == 4 ]]; then install e.img e-install.log || fail "E: cut $cut: TE-BOOT's installer"; fi
  echo "E: cut after $cut operations: the preset '$got'; TE-BOOT's menu as over the base"
done
rm -f base-menu.img a-menu.img c.img d.img d-menu.img e.img
echo "results: ${RUN#"$ROOT"/}"
