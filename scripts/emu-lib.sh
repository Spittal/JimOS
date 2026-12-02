# Shared by scripts/emu-*.sh (sourced, not run): where the emulator and the stock firmware are, and the steps
# every run takes. Emulator only: every NAND image is a local file.
#
#   emu_need [mkyaffs2]     exit 1 unless the emulator is built and the stock firmware is unpacked and unchanged
#                           (and, if asked, mkyaffs2 is built)
#   emu_dir <dir>...        make run directories, each with the gui/ui.json op1emu looks for where it runs
#   emu_nand <dir> <name>   make the NAND image <dir>/<name>: a YAFFS2 filesystem holding <dir>/fs-root, laid
#                           out from block 132 as op1emu's provisioning tool does (its build and conversion
#                           functions; its own entry point nests files under content/)

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
EMU="$ROOT/.cache/op1emu/build/op1emu"
TEBOOT="$ROOT/local/stock/246/te-boot.ldr"
MKYAFFS2="$ROOT/.cache/yaffs2utils/mkyaffs2"

emu_need() {
  [[ -x "$EMU" ]] || { echo "emulator missing: run scripts/bootstrap-emulator.sh" >&2; exit 1; }
  [[ "${1:-}" != mkyaffs2 || -x "$MKYAFFS2" ]] || {
    echo "mkyaffs2 missing: see docs/experiments/README.md, E6" >&2; exit 1; }
  python3 -I "$ROOT/tools/stock_fw.py" verify >/dev/null || {
    echo "stock firmware missing or changed: run tools/stock_fw.py extract" >&2; exit 1; }
}

emu_dir() {
  local dir
  for dir; do
    mkdir -p "$dir/gui"
    ln -s "$ROOT/.cache/op1emu/gui/ui.json" "$dir/gui/ui.json"
  done
}

emu_nand() {
  python3 -I - "$ROOT/.cache/op1emu/tools" "$1" "$2" "$MKYAFFS2" <<'EOF'
import sys
from pathlib import Path
sys.path.insert(0, sys.argv[1])
import provision_nand as p
run = Path(sys.argv[2])
p.build_yaffs(run / "fs-root", run / "fs.yaffs2", sys.argv[4])
pages = p.provision(run / "fs.yaffs2", run / sys.argv[3])
print(f"nand: {pages} YAFFS2 pages at block 132")
EOF
}
