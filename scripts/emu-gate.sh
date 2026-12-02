#!/usr/bin/env bash
# The emulator gate (SAFETY.md S2, S5): may this exact package go to hardware?
#
#   scripts/emu-gate.sh [--diagnostic-inputs] [--confirmed A] <package.op1>      (made by tools/mkpkg.py build)
#
# --diagnostic-inputs: the pin watch diagnostic (SAFETY.md S8, E73) may store to the ports' input enables; the
# record says so, and tools/mkpkg.py release refuses it (run from RAM only).
# --confirmed S: built for an owner-confirmed Samsung-panel unit: checked on the
# Samsung panel (the codec answering as a BF524C's), and on the default panel and
# variant A, where the codec answers 0: it must send nothing to the panel.
# --confirmed A: the image is built for a unit whose owner confirmed panel
# variant A (jim_op1_panel_init's `confirmed`, SAFETY.md S8). It is checked on
# A with TE-BOOT's probe answers, on A with probe answers that read as nothing
# (it must still play exactly A's traffic), and on B (it must stop). The record
# says so.
#
# 1. tools/mkpkg.py check: every S2 rule.
# 2. A NAND laid out as a unit's: the stock TE-BOOT at block 0, the stock
#    application at block 4, a YAFFS2 filesystem from block 132.
# 3. The stock TE-BOOT, in op1emu, installs the package with its own installer
#    (patch 0004, E15), as its upload mode would.
# 4. tools/emu_gate.py nand: TE-BOOT's blocks 0-3 byte-identical, spare bytes
#    included; the image from block 4 byte for byte; the rest of blocks 4-131
#    erased.
# 5. ADI's boot ROM boots that NAND as a unit would with COM not held (E6), once
#    per panel variant (patch 0006), traced: the panel traffic must equal
#    TE-BOOT's for variant A, frames included, and stop on TE-BOOT's common
#    prefix with no frame for the default panel, B and C2 (scripts/emu-panel-lib.sh).
# 6. Only if all pass: tools/emu_gate.py record writes build/gate/<package sha256>.json,
#    which tools/mkpkg.py release requires.
#
# Emulator only: every NAND image is a local file; nothing is written to a device.
# Runs in local/emu-runs/gate-<timestamp>/.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
EMU="$ROOT/.cache/op1emu/build/op1emu"
TEBOOT="$ROOT/local/stock/246/te-boot.ldr"
VDK="$ROOT/local/stock/246/OP1_vdk.ldr"
MKYAFFS2="$ROOT/.cache/yaffs2utils/mkyaffs2"
REF="$ROOT/local/emu-runs/pins-teboot"
CONFIRMED=""
# How long each boot is watched (emulated ms): a run that must send nothing to the panel, this long;
# a run that must show a frame, this long after its first frame too. An image that waits before
# starting (E27) or plays its script in slow motion (E28) needs longer: JIM_GATE_RUN_MS.
RUN_MS="${JIM_GATE_RUN_MS:-6000}"
[[ "$RUN_MS" =~ ^[0-9]+$ && "$RUN_MS" -ge 6000 ]] || { echo "JIM_GATE_RUN_MS: at least 6000" >&2; exit 2; }
TAIL_MS=$(( RUN_MS > 6000 ? RUN_MS : 1000 ))
FRAME_MS=$(( RUN_MS > 60000 ? RUN_MS : 60000 ))
DIAG_INPUTS=0
if [[ "${1:-}" == "--diagnostic-inputs" ]]; then DIAG_INPUTS=1; shift; fi  # SAFETY.md S8, E73: never released
export JIM_GATE_DIAG_INPUTS=$DIAG_INPUTS
if [[ "${1:-}" == "--confirmed" ]]; then CONFIRMED="$2"; shift 2; fi
[[ $# -eq 1 && ( -z "$CONFIRMED" || "$CONFIRMED" == A || "$CONFIRMED" == S ) ]] || {
  echo "usage: scripts/emu-gate.sh [--diagnostic-inputs] [--confirmed A|S] <package.op1>" >&2; exit 2; }
PKG="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"

[[ -x "$EMU" ]] || { echo "emulator missing: run scripts/bootstrap-emulator.sh" >&2; exit 1; }
[[ -x "$MKYAFFS2" ]] || { echo "mkyaffs2 missing: see docs/experiments/README.md, E6" >&2; exit 1; }
python3 -I "$ROOT/tools/stock_fw.py" verify >/dev/null || {
  echo "stock firmware missing or changed: run tools/stock_fw.py extract" >&2; exit 1; }
python3 -I "$ROOT/tools/mkpkg.py" check "$PKG"
source "$ROOT/scripts/emu-panel-lib.sh"

RUN="$ROOT/local/emu-runs/gate-$(date +%Y%m%d-%H%M%S)"
mkdir -p "$RUN/install/gui" "$RUN/install/fs-root"
ln -s "$ROOT/.cache/op1emu/gui/ui.json" "$RUN/install/gui/ui.json"
echo placeholder > "$RUN/install/fs-root/keep.txt"
checks=()
fail() { echo "GATE FAILED: $1"; echo "run: ${RUN#"$ROOT"/}"; exit 1; }

# 2. The NAND as a unit's.
python3 -I - "$ROOT/.cache/op1emu/tools" "$RUN/install" "$MKYAFFS2" <<'EOF' >/dev/null
import sys
from pathlib import Path
sys.path.insert(0, sys.argv[1])
import provision_nand as p
run = Path(sys.argv[2])
p.build_yaffs(run / "fs-root", run / "fs.yaffs2", sys.argv[3])
p.provision(run / "fs.yaffs2", run / "nand.img")
EOF
python3 -I "$ROOT/tools/emu_nand_boot.py" install "$RUN/install/nand.img" "$TEBOOT" 0 >/dev/null
python3 -I "$ROOT/tools/emu_nand_boot.py" install "$RUN/install/nand.img" "$VDK" 4 >/dev/null
cp "$RUN/install/nand.img" "$RUN/nand-before.img"

# 3. TE-BOOT's own installer.
printf 'wait 8000\nquit\n' > "$RUN/install/script.txt"
(cd "$RUN/install" && OP1EMU_UPLOAD_PACKAGE="$PKG" OP1EMU_UPLOAD_FORCE=0 OP1EMU_NAND_TRACE=nand.trace \
  OP1EMU_OTP_TRACE=otp.trace OP1EMU_TWI_TRACE=twi.trace "$EMU" nand.img "$TEBOOT" --headless --deterministic \
  --input-script script.txt > run.log 2>&1) || true
grep -q 'upload hook: installer returned 1' "$RUN/install/run.log" || fail "TE-BOOT's installer did not succeed"
cp "$RUN/install/nand.img" "$RUN/nand-after.img"
echo "install: TE-BOOT's installer returned 1"
checks+=(install=ok)

# 4. What it wrote.
python3 -I "$ROOT/tools/emu_gate.py" nand "$RUN/nand-before.img" "$RUN/nand-after.img" "$PKG" || fail "NAND"
checks+=(nand=ok)

# 5. The boot ROM boots it, once per panel variant (for a confirmed-A image: A, A unread, B).
runs=("" a b c2 samsung)
[[ "$CONFIRMED" == A ]] && runs=(a a-unread b)
[[ "$CONFIRMED" == S ]] && runs=(samsung none-default none-a)
for run in "${runs[@]}"; do
  variant="${run%-unread}" answer="" expect=""
  [[ "$run" == *-unread ]] && answer="0 0 0 0 0"
  [[ "$run" == none-* ]] && variant="${run#none-}" expect=none
  [[ "$variant" == default ]] && variant=""
  name="${run:-default}" dir="$RUN/boot-${run:-default}"
  panel_reference "$REF${variant:+-$variant}" "$variant"
  mkdir -p "$dir/gui"
  ln -s "$ROOT/.cache/op1emu/gui/ui.json" "$dir/gui/ui.json"
  if [[ -z "$expect" && ( "$variant" == a || "$variant" == samsung ) ]]; then
    printf 'wait-frames 1 %s\nwait 1000\nscreenshot screen.ppm\nwait %s\nquit\n' "$FRAME_MS" "$TAIL_MS" > "$dir/script.txt"
  else
    printf 'wait %s\nquit\n' "$RUN_MS" > "$dir/script.txt"
  fi
  (cd "$dir" && env $(panel_env "$variant") OP1EMU_OTP_FAKE_KEY=1 OP1EMU_PANEL_ANSWER="$answer" \
    OP1EMU_PIN_TRACE=pins.trace OP1EMU_TWI_TRACE=twi.trace \
    OP1EMU_MMR_TRACE=mmr.trace \
    "$EMU" "$RUN/nand-after.img" --nand-snapshot --headless --deterministic --input-script script.txt \
    > run.log 2>&1) || true
  echo -n "boot, panel $name: "
  if [[ "$expect" == none ]]; then
    python3 -I "$ROOT/tools/panel_script.py" none "$dir/pins.trace" "$dir/twi.trace" || fail "panel $name"
  else
    panel_verify "$variant" "$REF${variant:+-$variant}" "$dir" || fail "panel $name"
  fi
  checks+=("panel-$name=ok")
  if [[ -z "$expect" && ( "$variant" == a || "$variant" == samsung ) ]]; then
    [[ -s "$dir/screen.ppm" ]] || fail "panel $name: no complete frame"
    command -v sips >/dev/null && sips -s format png "$dir/screen.ppm" --out "$dir/screen.png" >/dev/null
    checks+=("frame-$name=ok")
  fi
done

[[ -n "$CONFIRMED" ]] && checks+=("confirmed-$CONFIRMED=ok")
[[ "$DIAG_INPUTS" == 1 ]] && checks+=("diagnostic-inputs=ok")

# 6. The record.
python3 -I "$ROOT/tools/emu_gate.py" record "$PKG" "$RUN" "${checks[@]}"
# The NAND images (about 1 GB a run) once the record is written: the verdict is in the record, the traces and
# screens stay. 308 runs had filled the disk (2026-12-01).
rm -f "$RUN"/nand-before.img "$RUN"/nand-after.img "$RUN"/install/nand.img
echo "gate passed; run: ${RUN#"$ROOT"/}"
