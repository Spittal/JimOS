#!/usr/bin/env bash
# E136: the NFC's page mode (DMA2) against the core's reads, in op1emu, never on a unit.
#
#   scripts/emu-nand-dma.sh
#
# A NAND laid out as a unit's, TE-BOOT's installer installing a package of jimos-os-nanddma (so the storage holds pages
# TE's code wrote, with the NFC's ECC in their spare), booted by the boot ROM, read only (no --nand-rw): its self-test
# reads 256 pages both ways and logs whether the bytes and the ECC agree, and the time each way took (emulator cycles:
# only indicative). Passes when every page agrees, none failed, the page mode stayed on and the stored ECC words match
# the NFC's. Results in local/emu-runs/nanddma-<timestamp>/.
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/emu-lib.sh"
emu_need mkyaffs2
APP="$ROOT/build/bfin-sim/platform/op1/jimos-os-nanddma.ldr"
J="python3 -I $ROOT/tools/jimos.py"
RUN="$ROOT/local/emu-runs/nanddma-$(date +%Y%m%d-%H%M%S)"
emu_dir "$RUN"
cd "$RUN"
fail() { echo "FAILED: $*"; pkill -f "op1emu ../nand.img" || true; exit 1; }

mkdir fs-root
echo placeholder > fs-root/keep.txt
emu_nand "$RUN" nand.img >/dev/null
python3 -I "$ROOT/tools/emu_nand_boot.py" install nand.img "$TEBOOT" 0 >/dev/null
printf 'wait 45000\nquit\n' > install.txt
python3 -I "$ROOT/tools/mkpkg.py" build "$APP" "$ROOT/build/pkg/NANDDMA.OP1" > /dev/null
cp nand.img before.img
OP1EMU_UPLOAD_PACKAGE="$ROOT/build/pkg/NANDDMA.OP1" OP1EMU_UPLOAD_FORCE=0 "$EMU" nand.img "$TEBOOT" --headless \
  --deterministic --input-script install.txt > install.log 2>&1 || true
grep -q 'installer returned 1' install.log || fail "TE-BOOT's installer"
python3 -I "$ROOT/tools/emu_gate.py" nand before.img nand.img "$ROOT/build/pkg/NANDDMA.OP1" > /dev/null ||
  fail "the gate's NAND check after the install"

printf 'wait-frames 1 300000\nwait 400000\nquit\n' > hold.txt
mkdir -p b1 && ln -sf ../gui b1/gui
(cd b1 && OP1EMU_PANEL=a OP1EMU_CODEC_READ= OP1EMU_OTP_FAKE_KEY=1 "$EMU" ../nand.img --headless --deterministic \
  --input-script ../hold.txt > ../boot.log 2>&1 &)
for _ in $(seq 1 100); do # read whole, then searched: `| grep -q` under pipefail can fail by SIGPIPE
  log="$($J log --target emu --once 2>/dev/null || true)"
  [[ "$log" == *"nanddma: summary read us"* && "$log" == *"store: mounted"* ]] && break
  sleep 3
done
$J log --target emu --once > log.txt 2>&1 || true
pkill -f "op1emu ../nand.img" || true
grep -E "nanddma:|store: (mounted|mount:|nand page mode|ecc)" log.txt | sed 's/^/   /'
grep -q "nanddma: summary read us" log.txt || fail "the self-test didn't finish"
grep -q "nanddma: page mode state 1," log.txt || fail "the page mode wasn't on"
grep -q "nanddma: stack buffer refused 1, state after 1" log.txt || fail "a stack buffer not refused"
grep -q "nanddma: pages failed 0, page mode state now 1" log.txt || fail "a page failed"
grep -q "nanddma: pages differing: data 0, spare 0" log.txt || fail "the bytes differ"
grep -q "nanddma: pages whose ecc differs 0," log.txt || fail "the ECC differs"
grep -q "nanddma: stored ecc same [1-9][0-9]*, differing 0" log.txt || fail "the stored ECC words"
grep -q "nand page mode: reads [1-9][0-9]*, by the core 0" log.txt || fail "the mount didn't read by the page mode"
rm -f nand.img before.img
echo "passed: results ${RUN#"$ROOT"/}"
