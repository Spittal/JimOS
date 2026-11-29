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

# reference <dir> <variant>: TE-BOOT to its menu (or as far as it gets), traced, once.
reference() {
  local dir="$1" variant="$2"
  [[ -s "$dir/pins.trace" && -s "$dir/twi.trace" ]] && return
  echo "reference: TE-BOOT, panel ${variant:-default}, traced"
  rm -rf "$dir"
  mkdir -p "$dir/gui"
  ln -s "$ROOT/.cache/op1emu/gui/ui.json" "$dir/gui/ui.json"
  printf 'wait-frames 1 300000\nwait 8000\nscreenshot menu.ppm\nquit\n' > "$dir/script.txt"
  (cd "$dir" && OP1EMU_PANEL="$variant" OP1EMU_PIN_TRACE=pins.trace OP1EMU_TWI_TRACE=twi.trace "$EMU" erased.nand \
    "$TEBOOT" --te-boot --nand-snapshot --headless --deterministic --input-script script.txt > run.log 2>&1) || true
}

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
reference "$REF" ""
RUN="$(image_run "")"
echo "panel default, image run: ${RUN#"$ROOT"/}"
python3 -I "$ROOT/tools/panel_script.py" compare "$REF/pins.trace" "$REF/twi.trace" "$RUN/pins.trace" "$RUN/twi.trace" || status=1
for variant in a b c2; do
  reference "$REF-$variant" "$variant"
  RUN="$(image_run "$variant")"
  echo "panel $variant, image run: ${RUN#"$ROOT"/}"
  check=prefix
  [[ "$variant" == a ]] && check=compare
  python3 -I "$ROOT/tools/panel_script.py" "$check" "$REF-$variant/pins.trace" "$REF-$variant/twi.trace" \
    "$RUN/pins.trace" "$RUN/twi.trace" || status=1
done
exit $status
