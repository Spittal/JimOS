#!/usr/bin/env bash
# M2.1's emulator check (SAFETY.md S8): does an image's panel driver put exactly
# TE-BOOT's traffic on the panel's bus and I2C, in order, never sooner?
#
#   scripts/emu-panel-check.sh [image.ldr]   default: the hello image
#
# For each panel (default, and op1emu patch 0006's a, b, c2):
# 1. The reference, once: the stock TE-BOOT booted to its menu with the pin and
#    TWI traces (patches/op1emu 0001, 0005), in local/emu-runs/pins-teboot[-v]/.
# 2. The image booted the real way (scripts/emu-e6.sh --boot-rom: ADI's boot ROM,
#    TE-BOOT's INIT, the image from NAND block 4) with the same traces.
# 3. Variant A and the Samsung panel (the codec answering as a BF524C's, op1emu 0012), the
#    ones the driver identifies and plays: tools/panel_script.py
#    compare, TE-BOOT's traffic exactly, then only its per-frame command. The
#    others (the default panel has no positive test yet, E19; B and C2 have no
#    script): prefix, stopped where TE-BOOT's paths part, no frame.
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
  mmr="$(mktemp -t jimos-mmr)"
  result="$(env $(panel_env "$1") OP1EMU_PIN_TRACE="$pins" OP1EMU_MMR_TRACE="$mmr" "$ROOT/scripts/emu-e6.sh" \
    --boot-rom "$IMAGE" | tail -1)"
  run="$ROOT/${result#results: }"
  mv "$pins" "$run/pins.trace"
  mv "$mmr" "$run/mmr.trace"
  echo "$run"
}

status=0
for variant in "" a b c2 samsung; do
  ref="$REF${variant:+-$variant}"
  panel_reference "$ref" "$variant"
  RUN="$(image_run "$variant")"
  echo "panel ${variant:-default}, image run: ${RUN#"$ROOT"/}"
  panel_verify "$variant" "$ref" "$RUN" || status=1
done
exit $status
