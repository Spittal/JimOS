#!/usr/bin/env bash
# Everything CI checks, runnable locally. Fast checks first.
#
#   scripts/check.sh            safety, layering, tables, host build + tests
#   scripts/check.sh --device   also the Blackfin build, its tests in the simulator,
#                               and the cycle benchmark (needs scripts/bootstrap-toolchain.sh)
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

say() { printf '\n\033[1;36m==> %s\033[0m\n' "$*"; }

say "safety rules (SAFETY.md)"
python3 -I tools/check_safety.py --self-test
python3 -I tools/check_safety.py

say "module layering (docs/architecture.md)"
python3 -I tools/check_layers.py

say "generated tables are current"
python3 -I tools/gen_tables.py --check

say "host build and tests"
cmake --preset host >/dev/null
cmake --build --preset host
ctest --preset host

if [[ "${1:-}" == "--device" ]]; then
  say "Blackfin build and tests (simulator)"
  cmake --preset bfin-sim >/dev/null
  cmake --build --preset bfin-sim
  ctest --preset bfin-sim
  say "cycle benchmark"
  ctest --test-dir build/bfin-sim -L bench --verbose | grep -E '^[0-9]+: ' | sed -E 's/^[0-9]+: //'
fi

say "all checks passed"
