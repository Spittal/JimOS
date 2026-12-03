#!/usr/bin/env bash
# Everything CI checks, runnable locally, in two tiers.
#
#   scripts/check.sh            about 2 s: safety, layering, tables, the Mac build and tests, the Blackfin build.
#                               Before every commit.
#   scripts/check.sh --device   also the Blackfin tests in GDB's simulator (in parallel, about 100 s) and the cycle
#                               benchmark: when core/ or engines/ change (the DSP's bits on the Blackfin), and before
#                               a release. They never exercise the drivers (platform/op1).
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

say() { printf '\n\033[1;36m==> %s\033[0m\n' "$*"; }
jobs=$(sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 4)

say "safety rules (SAFETY.md)"
python3 -I tools/check_safety.py --self-test
python3 -I tools/check_safety.py

say "module layering (docs/architecture.md)"
python3 -I tools/check_layers.py

say "the unit's claim (docs/parallel.md)"
python3 -I tools/test_device_lock.py
python3 -I tools/test_jimos_usb.py

say "generated tables are current"
python3 -I tools/gen_tables.py --check
python3 -I tools/gen_logo.py --check

say "host build and tests"
cmake --preset host >/dev/null
cmake --build --preset host
ctest --preset host -j "$jobs"

say "Blackfin build"
if [[ -x .cache/toolchain/bfin/bin/bfin-elf-gcc ]]; then
  cmake --preset bfin-sim >/dev/null
  cmake --build --preset bfin-sim
else
  echo "no Blackfin toolchain (scripts/bootstrap-toolchain.sh): skipped"
fi

if [[ "${1:-}" == "--device" ]]; then
  say "Blackfin tests (simulator, $jobs at a time)"
  ctest --preset bfin-sim -j "$jobs"
  say "cycle benchmark"
  ctest --test-dir build/bfin-sim -L bench --verbose | grep -E '^[0-9]+: ' | sed -E 's/^[0-9]+: //'
fi

say "all checks passed"
