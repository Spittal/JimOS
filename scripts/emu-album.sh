#!/usr/bin/env bash
# M7 (E129; ADR 0010, the owner: the album saved as it records), end to end in op1emu, never on a unit.
#
#   scripts/emu-album.sh
#
# TE-BOOT's own installer installing the jimos-os just built, booted by the boot ROM from a writable NAND:
#   1  the album (COM), T1 records about 2 minutes (the recorder's memory holds ~38 s: a ring, streamed out as it grows), T3 stops: the log must say the recording was saved (streamed to the
#      NAND as it grew through the write queue, its first chunk and header last);
#   2  a new boot: the recording read back at start, a few pages a pass, its length in the log.
# Results in local/emu-runs/album-<timestamp>/.
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/emu-lib.sh"
emu_need mkyaffs2
APP="$ROOT/build/bfin-sim/platform/op1/jimos-os.ldr"
J="python3 -I $ROOT/tools/jimos.py"
RUN="$ROOT/local/emu-runs/album-$(date +%Y%m%d-%H%M%S)"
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

# A boot from the NAND (writable) held open for `jimos` over USB/IP; $1 a name, $2 the commands to run.
boot() {
  printf 'wait-frames 1 300000\nwait 200000\nquit\n' > hold.txt
  mkdir -p "b$1" && ln -sf ../gui "b$1/gui" # its own directory: the installer's otp.bin (no key) not read
  (cd "b$1" && OP1EMU_PANEL=a OP1EMU_CODEC_READ= OP1EMU_OTP_FAKE_KEY=1 "$EMU" ../nand.img --nand-rw --headless \
    --deterministic --input-script ../hold.txt > "../boot-$1.log" 2>&1 &)
  for _ in $(seq 1 60); do # read whole, then searched: `| grep -q` under pipefail can fail by SIGPIPE
    log="$($J log --target emu --once 2>/dev/null || true)"
    [[ "$log" == *"store: mounted"* ]] && break
    sleep 3
  done
  eval "$2"
  $J log --target emu --once > "log-$1.txt" 2>&1 || true
  pkill -f "op1emu ../nand.img" || true
  while pgrep -f "op1emu ../nand.img" > /dev/null; do sleep 1; done # gone, with the NAND written back
}


boot 1 "$J do 'tap usb; tap t1; wait 120000; tap t3' --target emu > do.txt 2>&1 || fail 'boot 1: the keys'; \
  for _ in \$(seq 1 100); do log=\"\$($J log --target emu --once 2>/dev/null || true)\"; \
  [[ \"\$log\" == *'recording saved'* ]] && break; sleep 3; done"
grep -q "album: recording saved" log-1.txt || fail "1: the recording wasn't saved"
echo "1: recorded on the album; $(grep 'album:' log-1.txt | tail -1 | cut -c12-)"

boot 2 "for _ in \$(seq 1 60); do log=\"\$($J log --target emu --once 2>/dev/null || true)\"; \
  [[ \"\$log\" == *'recording read back'* ]] && break; sleep 3; done"
frames=$(sed -n 's/.*recording read back: frames \([0-9]*\).*/\1/p' log-2.txt | tail -1)
[[ -n "$frames" && "$frames" -gt 3528000 ]] || fail "2: not read back past 80 s (frames: ${frames:-none})"
echo "2: a new boot read the recording back: $frames frames ($((frames / 44100)) s)"
rm -f nand.img
echo "results: ${RUN#"$ROOT"/}"
