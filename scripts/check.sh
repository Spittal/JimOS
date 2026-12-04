#!/usr/bin/env bash
# Everything CI checks, runnable locally, in two tiers.
#
#   scripts/check.sh            about 2 s: safety, layering, tables, the Mac build and tests, the Blackfin build.
#                               Before every commit.
#   scripts/check.sh --device   also the Blackfin tests in GDB's simulator and the cycle benchmark, in one parallel
#                               run (about 130 s on 14 cores; test_eq's golden is the longest pole): when core/ or
#                               engines/ change (the DSP's bits on the Blackfin), and before a release. They never
#                               exercise the drivers (platform/op1).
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
  # The tests and the benchmark in one parallel run (long tests are sharded, tests/CMakeLists.txt). Verbose, so the
  # benchmark's lines are in the log: each prefixed with its test's number, in order within a test.
  say "Blackfin tests and cycle benchmark (simulator, $jobs at a time)"
  log=build/bfin-sim/check-device.log
  if ! ctest --test-dir build/bfin-sim -j "$jobs" --verbose 2>&1 | tee "$log" |
       grep --line-buffered -E '^ *[0-9]+/[0-9]+ Test +#|tests passed'; then
    echo "the failures' output:"
    ctest --test-dir build/bfin-sim --rerun-failed --output-on-failure || true
    exit 1
  fi
  say "cycle benchmark"
  # Today's order: the bench tests by number, each one's lines as it printed them.
  bench=$(ctest --test-dir build/bfin-sim -N -L bench | sed -nE 's/^ *Test +#([0-9]+): .*/\1/p' | paste -sd'|' -)
  grep -E "^($bench): " "$log" | sort -t: -k1,1n -s | sed -E 's/^[0-9]+: //'
fi

say "all checks passed"
