#!/usr/bin/env bash
# Experiment E6: does the stock TE-BOOT load an application image we built?
#
#   scripts/emu-e6.sh [--boot-rom] [image.ldr]
#                                     default: build/bfin-sim/platform/op1/jimos-emu-hello.ldr
#
# Builds an op1emu NAND image whose YAFFS2 root holds the given image as
# /yaffs2/OP1_vdk.ldr (where TE-BOOT looks for the application), boots the stock
# TE-BOOT normally (COM not held), and records screenshots, the display, I2C,
# NAND and OTP read traces. Results in local/emu-runs/e6-<timestamp>/.
#
# By default op1emu loads TE-BOOT from the host (its LDR argument). With
# --boot-rom op1emu starts with no LDR argument and ADI's boot ROM boots from
# the NAND boot area, laid out as TE's boot stream expects
# (tools/emu_nand_boot.py): the stock te-boot.ldr at block 0 and the image at
# block 4. TE's INIT routine (te-boot.ldr's first DXE) sends the ROM to block 4
# when the OTP key page 0xD8 is set and COM is not held, so the run sets
# OP1EMU_OTP_FAKE_KEY=1 (a made-up key, patch 0003): a plaintext image does
# not use it; TE's encrypted stock image cannot be decrypted with it.
#
# Emulator only: the NAND image is a local file, opened read-only
# (--nand-snapshot). The emulator's OTP is synthetic, so a result that depends
# on OTP contents does not carry over to a real OP-1 (docs/experiments, E6).
#
# Needs: scripts/bootstrap-emulator.sh, tools/stock_fw.py extract, and
# .cache/yaffs2utils/mkyaffs2 (docs/experiments, E6, for how it was built).
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/emu-lib.sh"
BOOT_ROM=0
if [[ "${1:-}" == "--boot-rom" ]]; then BOOT_ROM=1; shift; fi
IMAGE="$(cd "$(dirname "${1:-$ROOT/build/bfin-sim/platform/op1/jimos-emu-hello.ldr}")" && pwd)/$(basename "${1:-jimos-emu-hello.ldr}")"

emu_need mkyaffs2
[[ -f "$IMAGE" ]] || { echo "no image: $IMAGE" >&2; exit 1; }
python3 -I "$ROOT/tools/mkldr.py" check "$IMAGE" >/dev/null || { echo "malformed LDR: $IMAGE" >&2; exit 1; }

RUN="$ROOT/local/emu-runs/e6-$(date +%Y%m%d-%H%M%S)"
emu_dir "$RUN"
mkdir "$RUN/fs-root"
cp "$IMAGE" "$RUN/fs-root/OP1_vdk.ldr"
emu_nand "$RUN" e6.nand  # YAFFS2 with the image at its root
TEBOOT_ARG=("$TEBOOT")
FAKE_KEY=0
if (( BOOT_ROM )); then
  python3 -I "$ROOT/tools/emu_nand_boot.py" install "$RUN/e6.nand" "$TEBOOT" 0
  python3 -I "$ROOT/tools/emu_nand_boot.py" install "$RUN/e6.nand" "$IMAGE" 4
  TEBOOT_ARG=()
  FAKE_KEY=1
fi

# EMU_HOLD_MS=n keeps the emulator running n ms more after the last screenshot, for a client on its
# USB/IP port (3240), for example: tools/jimos.py log --target emu. EMU_INPUT="tap synth; tap t1" runs
# op1emu headless commands (';'-separated) after the last screenshot, before the hold.
EXTRA="$(printf '%s' "${EMU_INPUT:-}" | tr ';' '\n' | sed 's/^ *//')"
cat > "$RUN/script.txt" <<EOF
wait-frames 1 60000
screenshot first.ppm
wait 5000
screenshot t5.ppm
wait 10000
screenshot t15.ppm
${EXTRA}
${EMU_HOLD_MS:+wait $EMU_HOLD_MS}
quit
EOF

cd "$RUN"
OP1EMU_OTP_FAKE_KEY=$FAKE_KEY OP1EMU_TWI_TRACE=twi.trace OP1EMU_DISPLAY_TRACE=display.trace OP1EMU_NAND_TRACE=nand.trace \
  OP1EMU_OTP_TRACE=otp.trace "$EMU" e6.nand ${TEBOOT_ARG[@]+"${TEBOOT_ARG[@]}"} --nand-snapshot \
  --headless --deterministic --input-script script.txt > run.log 2>&1 || echo "emulator exit status $?"
shopt -s nullglob
if command -v sips >/dev/null; then
  for f in *.ppm; do sips -s format png "$f" --out "${f%.ppm}.png" >/dev/null; done
fi
echo "results: ${RUN#"$ROOT"/}"
