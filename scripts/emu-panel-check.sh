#!/usr/bin/env bash
# M2.1's emulator check (SAFETY.md S8): does an image's panel driver put exactly
# TE-BOOT's traffic on the panel's bus and I2C, in order, never sooner?
#
#   scripts/emu-panel-check.sh [image.ldr]   default: the hello image
#
# 1. The reference, once: the stock TE-BOOT booted to its menu with the pin and
#    TWI traces (patches/op1emu 0001, 0005), in local/emu-runs/pins-teboot/.
# 2. The image booted the real way (scripts/emu-e6.sh --boot-rom: ADI's boot ROM,
#    TE-BOOT's INIT, the image from NAND block 4) with the same traces.
# 3. tools/panel_script.py compare. Exit 0 only if they agree.
# 4. The same for the other panel variants (op1emu patch 0006, OP1EMU_PANEL=a|b|c2).
#    Variant A has its own script: the image must send exactly TE-BOOT's traffic
#    for it, then only TE-BOOT's per-frame command. B and C2 have none: the image
#    must stop where TE-BOOT takes their path, having sent only what TE-BOOT
#    sends them (prefix), and then send no frame.
#
# Emulator only: NAND images are local files opened read-only.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
EMU="$ROOT/.cache/op1emu/build/op1emu"
TEBOOT="$ROOT/local/stock/246/te-boot.ldr"
REF="$ROOT/local/emu-runs/pins-teboot"
IMAGE="${1:-$ROOT/build/bfin-sim/platform/op1/jimos-emu-hello.ldr}"

[[ -x "$EMU" ]] || { echo "emulator missing: run scripts/bootstrap-emulator.sh" >&2; exit 1; }
[[ -f "$TEBOOT" ]] || { echo "stock firmware missing: run tools/stock_fw.py extract" >&2; exit 1; }

source "$ROOT/scripts/emu-panel-lib.sh"

# image_run <variant>: the image booted the real way, traced; prints the run directory.
image_run() {
  local pins result run
  pins="$(mktemp -t jimos-pins)"
  result="$(OP1EMU_PANEL="$1" OP1EMU_PIN_TRACE="$pins" "$ROOT/scripts/emu-e6.sh" --boot-rom "$IMAGE" | tail -1)"
  run="$ROOT/${result#results: }"
  mv "$pins" "$run/pins.trace"
  echo "$run"
}

status=0
for variant in "" a b c2; do
  ref="$REF${variant:+-$variant}"
  panel_reference "$ref" "$variant"
  RUN="$(image_run "$variant")"
  echo "panel ${variant:-default}, image run: ${RUN#"$ROOT"/}"
  panel_verify "$variant" "$ref" "$RUN" || status=1
done
exit $status
