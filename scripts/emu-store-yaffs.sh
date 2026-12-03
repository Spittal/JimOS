#!/usr/bin/env bash
# M7 storage stage 7 (E126): the store kept in the stock storage area, end to end in op1emu, never on a unit.
#
#   scripts/emu-store-yaffs.sh
#
# A NAND laid out as a unit's (TE-BOOT at block 0), TE-BOOT's own installer installing a package of the jimos-os just
# built (its YAFFS2 written by TE's code), booted by the boot ROM with the NAND writable:
#   1  `jimos restore` of a backup (a preset and a 300 KB sample) over USB/IP: the log must say it was saved to the
#      stock area;
#   2  a second boot: the files loaded from the stock area by the fast mount (E127); `jimos backup` equals the backup
#      restored;
#   3  TE-BOOT's installer installs a package of the same image (a firmware update; it erases blocks 4-131);
#   4  a third boot: TE's installer having written, a full mount; the files still load from the stock area, and the
#      backup still equals.
# Results in local/emu-runs/storey-<timestamp>/.
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/emu-lib.sh"
emu_need mkyaffs2
APP="$ROOT/build/bfin-sim/platform/op1/jimos-os.ldr"
J="python3 -I $ROOT/tools/jimos.py"
RUN="$ROOT/local/emu-runs/storey-$(date +%Y%m%d-%H%M%S)"
emu_dir "$RUN"
cd "$RUN"
fail() { echo "FAILED: $*"; pkill -f "op1emu ../nand.img" || true; exit 1; }

mkdir fs-root
echo placeholder > fs-root/keep.txt
emu_nand "$RUN" nand.img >/dev/null
python3 -I "$ROOT/tools/emu_nand_boot.py" install nand.img "$TEBOOT" 0 >/dev/null
printf 'wait 8000\nquit\n' > install.txt
python3 -I "$ROOT/tools/mkpkg.py" build "$APP" "$ROOT/build/pkg/STORETST.OP1" > /dev/null
OP1EMU_UPLOAD_PACKAGE="$ROOT/build/pkg/STORETST.OP1" OP1EMU_UPLOAD_FORCE=0 "$EMU" nand.img "$TEBOOT" --headless \
  --deterministic --input-script install.txt > install0.log 2>&1 || true
grep -q 'installer returned 1' install0.log || fail "TE-BOOT's installer installing the image"

# A backup to restore: a preset and a 300 KB sample.
python3 -I - backup.jbk <<'EOF'
import os, sys
files = [("sounds/synth/org.jimos.sub/emu 01.jsnd", b"preset " * 20), ("samples/emu big.wav", os.urandom(300 * 1024))]
open(sys.argv[1], "wb").write(b"JBK1" + len(files).to_bytes(4, "little") + b"".join(
    bytes((len(p),)) + p.encode() + len(b).to_bytes(4, "little") + b for p, b in files))
EOF

# A boot from the NAND (writable) held open for `jimos` over USB/IP; $1 a name, $2 the commands to run.
boot() {
  printf 'wait-frames 1 300000\nwait 200000\nquit\n' > hold.txt
  mkdir -p "b$1" && ln -sf ../gui "b$1/gui" # its own directory: the installer's otp.bin (no key) not read
  (cd "b$1" && OP1EMU_PANEL=a OP1EMU_CODEC_READ= OP1EMU_OTP_FAKE_KEY=1 "$EMU" ../nand.img --nand-rw --headless \
    --deterministic --input-script ../hold.txt > "../boot-$1.log" 2>&1 &)
  for _ in $(seq 1 60); do # read whole, then searched: `| grep -q` under pipefail can fail by SIGPIPE
    log="$($J log --target emu --once 2>/dev/null || true)"
    [[ "$log" == *"files loaded"* ]] && break
    sleep 3
  done
  eval "$2"
  $J log --target emu --once > "log-$1.txt" 2>&1 || true
  pkill -f "op1emu ../nand.img" || true
  while pgrep -f "op1emu ../nand.img" > /dev/null; do sleep 1; done # gone, with the NAND written back
}

boot 1 "$J restore backup.jbk --target emu > restore.txt 2>&1 || fail 'boot 1: restore'"
grep -q "saved to the NAND" restore.txt || fail "boot 1: the restore wasn't saved"
grep -q "saved to the stock area" log-1.txt || fail "boot 1: no save to the stock area in the log"
echo "1: restored over USB, saved to the stock area ($(grep -c 'saved to the stock area' log-1.txt) save(s))"

boot 2 "$J backup back2.jbk --target emu > backup2.txt 2>&1 || fail 'boot 2: backup'"
grep -q "files loaded 2" log-2.txt || fail "boot 2: the files didn't load from the stock area"
grep -q "mounted (fast)" log-2.txt || fail "boot 2: not the fast mount (E127)"
cmp -s backup.jbk back2.jbk || fail "boot 2: the backup differs"
echo "2: a new boot loaded both files from the stock area; the backup equals the one restored"

OP1EMU_UPLOAD_PACKAGE="$ROOT/build/pkg/STORETST.OP1" OP1EMU_UPLOAD_FORCE=0 "$EMU" nand.img "$TEBOOT" --headless --deterministic \
  --input-script install.txt > install1.log 2>&1 || true
grep -q 'installer returned 1' install1.log || fail "3: TE-BOOT's installer"
echo "3: TE-BOOT's installer installed a package (blocks 4-131 erased, region A with them)"

boot 4 "$J backup back4.jbk --target emu > backup4.txt 2>&1 || fail 'boot 4: backup'"
grep -q "files loaded 2" log-4.txt || fail "4: the files didn't load after the install"
grep -q "mounted (all)" log-4.txt || fail "4: TE's installer wrote, yet the fast mount was trusted (E127)"
cmp -s backup.jbk back4.jbk || fail "4: the backup differs after the install"
echo "4: after the firmware install the files still load from the stock area; the backup equals"
rm -f nand.img
echo "results: ${RUN#"$ROOT"/}"
