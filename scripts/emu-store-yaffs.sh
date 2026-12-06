#!/usr/bin/env bash
# E134 (ADR 0011): jimos-os on its own drive, end to end in op1emu, never on a unit.
#
#   scripts/emu-store-yaffs.sh
#
# A NAND laid out as a unit's (TE-BOOT at block 0), TE-BOOT's own installer installing a package of the jimos-os just
# built (its YAFFS2 written by TE's code), booted by the boot ROM with the NAND writable:
#   1  the storage mounts (its log); `jimos push` of a 300 KB sample and a preset over USB/IP, each on the NAND when
#      the tool returns; `jimos pull` gives them back; `jimos rm` of a third file; /OP1_vdk.ldr refused;
#   2  a second boot: the files there (`jimos backup` into a tar, compared), the removed one gone;
#   3  TE-BOOT's installer installs the package again (a firmware update) over the drive JimOS wrote: it returns 1 and
#      the gate's NAND check holds (blocks 0-3 unchanged, the image at block 4);
#   4  a third boot: JimOS mounts after it; the files still there.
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
printf 'wait 45000\nquit\n' > install.txt
python3 -I "$ROOT/tools/mkpkg.py" build "$APP" "$ROOT/build/pkg/STORETST.OP1" > /dev/null
install() { cp nand.img before.img
  OP1EMU_UPLOAD_PACKAGE="$ROOT/build/pkg/STORETST.OP1" OP1EMU_UPLOAD_FORCE=0 "$EMU" nand.img "$TEBOOT" --headless \
    --deterministic --input-script install.txt > "$1" 2>&1 || true
  grep -q 'installer returned 1' "$1" &&
    python3 -I "$ROOT/tools/emu_gate.py" nand before.img nand.img "$ROOT/build/pkg/STORETST.OP1" > /dev/null; }
install install0.log || fail "TE-BOOT's installer installing the image"

# A boot from the NAND (writable) held open for `jimos` over USB/IP; $1 a name, $2 the commands to run.
boot() {
  printf 'wait-frames 1 300000\nwait 400000\nquit\n' > hold.txt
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

head -c 300000 /dev/urandom > big.wav
printf 'preset ' > preset.jsnd
printf 'to remove' > gone.txt
boot 1 "$J push big.wav 'samples/emu big.wav' --target emu > push.txt 2>&1 || fail 'boot 1: push the sample'; \
  $J push preset.jsnd 'sounds/synth/org.jimos.gears/emu 01.jsnd' --target emu >> push.txt 2>&1 || fail 'boot 1: push'; \
  $J push gone.txt misc/gone.txt --target emu >> push.txt 2>&1 || fail 'boot 1: push'; \
  $J rm misc/gone.txt --target emu || fail 'boot 1: rm'; \
  $J push gone.txt OP1_vdk.ldr --target emu > refused.txt 2>&1 && fail 'boot 1: /OP1_vdk.ldr written'; \
  $J pull 'samples/emu big.wav' back1.wav --target emu > /dev/null || fail 'boot 1: pull'; \
  $J ls samples --target emu > ls1.txt || fail 'boot 1: ls'"
grep -q "store: mounted" log-1.txt || fail "boot 1: no mount in the log"
cmp -s big.wav back1.wav || fail "boot 1: the sample pulled back differs"
grep -q "emu big.wav  300000" ls1.txt || fail "boot 1: ls"
echo "1: $(grep 'store: mounted' log-1.txt | head -1 | cut -c12-); pushed, pulled the same, removed; TE-BOOT's file refused"
echo "   $(grep 'samples/emu big.wav' push.txt)"

boot 2 "$J backup back2.tar --target emu > backup2.txt 2>&1 || fail 'boot 2: backup'"
python3 -I - back2.tar big.wav preset.jsnd <<'EOF' || fail "boot 2: the backup"
import sys, tarfile
t = tarfile.open(sys.argv[1])
files = {m.name: t.extractfile(m).read() for m in t.getmembers() if m.isfile()}
want = {"samples/emu big.wav": open(sys.argv[2], "rb").read(),
        "sounds/synth/org.jimos.gears/emu 01.jsnd": open(sys.argv[3], "rb").read()}
for k, v in want.items():
    assert files.get(k) == v, k
assert "misc/gone.txt" not in files and "OP1_vdk.ldr" not in files
print("2: a new boot: the backup holds", ", ".join(sorted(files)))
EOF

install install1.log || fail "3: TE-BOOT's installer over JimOS's drive, or the gate's NAND check after it"
echo "3: TE-BOOT's installer installed the package again over JimOS's drive: blocks 0-3 unchanged, the image at 4"

boot 4 "$J pull 'samples/emu big.wav' back4.wav --target emu > /dev/null || fail 'boot 4: pull'"
grep -q "store: mounted" log-4.txt || fail "4: no mount after the install"
cmp -s big.wav back4.wav || fail "4: the sample differs after the install"
echo "4: after the install JimOS mounts; the sample the same ($(grep 'store: mounted' log-4.txt | head -1 | cut -c12-))"
grep "store:" log-4.txt | sed 's/^/   /'
rm -f nand.img before.img
echo "results: ${RUN#"$ROOT"/}"
