#!/usr/bin/env bash
# Boot the stock TE-BOOT in op1emu with an erased NAND, hold COM to reach its
# menu, screenshot it, and record every I2C write it makes (experiments E2, E3).
#
#   scripts/emu-teboot.sh            results in local/emu-runs/teboot-<timestamp>/
#
# Needs: scripts/bootstrap-emulator.sh, and your firmware unpacked with
#   python3 -I tools/stock_fw.py extract /path/to/op1_246.op1
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
EMU="$ROOT/.cache/op1emu/build/op1emu"
TEBOOT="$ROOT/local/stock/246/te-boot.ldr"

[[ -x "$EMU" ]] || { echo "emulator missing: run scripts/bootstrap-emulator.sh" >&2; exit 1; }
python3 -I "$ROOT/tools/stock_fw.py" verify >/dev/null || {
  echo "stock firmware missing or changed: run tools/stock_fw.py extract" >&2; exit 1; }

RUN="$ROOT/local/emu-runs/teboot-$(date +%Y%m%d-%H%M%S)"
mkdir -p "$RUN/gui"
ln -s "$ROOT/.cache/op1emu/gui/ui.json" "$RUN/gui/ui.json"
cat > "$RUN/script.txt" <<'EOF'
wait-frames 1 300000
wait 8000
screenshot menu.ppm
quit
EOF

cd "$RUN"
# --nand-snapshot: a missing NAND reads as erased and nothing is ever written.
OP1EMU_TWI_TRACE=twi.trace "$EMU" erased.nand "$TEBOOT" --te-boot --nand-snapshot \
  --headless --deterministic --input-script script.txt > run.log 2>&1

if command -v sips >/dev/null; then
  sips -s format png menu.ppm --out menu.png >/dev/null
fi
python3 -I "$ROOT/tools/twi_trace.py" summary twi.trace > twi-summary.txt
python3 -I "$ROOT/tools/twi_trace.py" verify twi.trace

echo "results: ${RUN#"$ROOT"/}"
