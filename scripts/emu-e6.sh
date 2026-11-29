#!/usr/bin/env bash
# Experiment E6: does the stock TE-BOOT load an application image we built?
#
#   scripts/emu-e6.sh [image.ldr]     default: build/bfin-sim/platform/op1/jimos-emu-hello.ldr
#
# Builds an op1emu NAND image whose YAFFS2 root holds the given image as
# /yaffs2/OP1_vdk.ldr (where TE-BOOT looks for the application), boots the stock
# TE-BOOT normally (COM not held), and records screenshots, the display trace
# and the I2C trace. Results in local/emu-runs/e6-<timestamp>/.
#
# Emulator only: the NAND image is a local file, opened read-only
# (--nand-snapshot). The emulator's OTP is synthetic, so a result that depends
# on OTP contents does not carry over to a real OP-1 (docs/experiments, E6).
#
# Needs: scripts/bootstrap-emulator.sh, tools/stock_fw.py extract, and
# .cache/yaffs2utils/mkyaffs2 (docs/experiments, E6, for how it was built).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
EMU="$ROOT/.cache/op1emu/build/op1emu"
TEBOOT="$ROOT/local/stock/246/te-boot.ldr"
MKYAFFS2="$ROOT/.cache/yaffs2utils/mkyaffs2"
IMAGE="$(cd "$(dirname "${1:-$ROOT/build/bfin-sim/platform/op1/jimos-emu-hello.ldr}")" && pwd)/$(basename "${1:-jimos-emu-hello.ldr}")"

[[ -x "$EMU" ]] || { echo "emulator missing: run scripts/bootstrap-emulator.sh" >&2; exit 1; }
[[ -x "$MKYAFFS2" ]] || { echo "mkyaffs2 missing: see docs/experiments/README.md, E6" >&2; exit 1; }
[[ -f "$IMAGE" ]] || { echo "no image: $IMAGE" >&2; exit 1; }
python3 -I "$ROOT/tools/stock_fw.py" verify >/dev/null || {
  echo "stock firmware missing or changed: run tools/stock_fw.py extract" >&2; exit 1; }
python3 -I "$ROOT/tools/mkldr.py" check "$IMAGE" >/dev/null || { echo "malformed LDR: $IMAGE" >&2; exit 1; }

RUN="$ROOT/local/emu-runs/e6-$(date +%Y%m%d-%H%M%S)"
mkdir -p "$RUN/gui" "$RUN/fs-root"
ln -s "$ROOT/.cache/op1emu/gui/ui.json" "$RUN/gui/ui.json"
cp "$IMAGE" "$RUN/fs-root/OP1_vdk.ldr"

# YAFFS2 with the image at its root, laid out as op1emu's provisioning tool does
# (its build and conversion functions; its own entry point nests files under content/).
python3 -I - "$ROOT/.cache/op1emu/tools" "$RUN" "$MKYAFFS2" <<'EOF'
import sys
from pathlib import Path
sys.path.insert(0, sys.argv[1])
import provision_nand as p
run = Path(sys.argv[2])
p.build_yaffs(run / "fs-root", run / "fs.yaffs2", sys.argv[3])
pages = p.provision(run / "fs.yaffs2", run / "e6.nand")
print(f"nand: {pages} YAFFS2 pages at block 132")
EOF

cat > "$RUN/script.txt" <<'EOF'
wait-frames 1 300000
screenshot first.ppm
wait 5000
screenshot t5.ppm
wait 10000
screenshot t15.ppm
quit
EOF

cd "$RUN"
OP1EMU_TWI_TRACE=twi.trace OP1EMU_DISPLAY_TRACE=display.trace "$EMU" e6.nand "$TEBOOT" --nand-snapshot \
  --headless --deterministic --input-script script.txt > run.log 2>&1 || echo "emulator exit status $?"
if command -v sips >/dev/null; then
  for f in *.ppm; do sips -s format png "$f" --out "${f%.ppm}.png" >/dev/null; done
fi
echo "results: ${RUN#"$ROOT"/}"
