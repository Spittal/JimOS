#!/usr/bin/env bash
# Everything CI checks, runnable locally, in two tiers.
#
#   scripts/check.sh            about 11 s warm: safety, layering, tables, the Mac build and tests (ctest 7 s), the
#                               Blackfin build.
#                               Before every commit.
#   scripts/check.sh --device   also the core's Blackfin tests in GDB's simulator and the cycle benchmark, in one
#                               parallel run, only those whose compiled program changed since they last passed (the
#                               simulator is deterministic: the same bytes, the same result): when core/ changes, and
#                               before a release. The run is the core's: its tests, its benchmarks, the test modules
#                               (tests/modules), and a module's own test only if its folder asks (DEVICE_CHECK,
#                               cmake/jim_module.cmake); a module alone is its author's choice (AGENTS.md; `jimos
#                               module test DIR --device`). They never exercise the drivers (platform/op1). 15 s with
#                               none to run; about 40 s after a change to core/ (every program links it; 54 programs,
#                               300 CPU-seconds, measured 2026-12-12). A Mac is kept awake while they run
#                               (caffeinate, E305).
#   scripts/check.sh --device --full   every one of them again, changed or not: at milestones.
#   scripts/check.sh --device --full --modules   and every module's own Blackfin tests with them (about 3 minutes on
#                               14 cores, 1,860 CPU-seconds; the longest, gears' and hottub's shards, over a minute
#                               each): at big milestones.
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

say "module manifests against their descriptors (ADR 0016, docs/modules.md)"
python3 -I tools/check_modules.py --self-test
python3 -I tools/test_module_declares.py
python3 -I tools/check_modules.py build/host/tools/module_info/jimos-module-info
python3 -I tools/check_module_docs.py

say "Blackfin build"
if [[ -x .cache/toolchain/bfin/bin/bfin-elf-gcc ]]; then
  cmake --preset bfin-sim >/dev/null
  cmake --build --preset bfin-sim
  say "the core's export table for module files (ADR 0018)"
  python3 -I tools/gen_exports.py --check
  say "a module file's code check: bad objects refused by mkjmod and by the loader (E250, ADR 0019)"
  python3 -I tools/test_modcheck.py >/dev/null
  say "the module SDK: a scaffold built outside the tree (ADR 0020, docs/modules.md)"
  python3 -I tools/jimos_sdk.py check
  say "the module author's commands, run for real (E322; about 5 s, skipped when nothing they read changed)"
  if [[ "${1:-}" == "--device" ]]; then
    python3 -I tools/test_module_commands.py
  else
    python3 -I tools/test_module_commands.py --if-changed
  fi
  say "L1 budget (docs/memory.md)"
  python3 -I tools/check_l1.py build/bfin-sim/platform/op1/jimos-os.elf
  say "The stack's worst case (docs/plans/audio-stack.md)"
  python3 -I tools/check_stack.py build/bfin-sim
else
  echo "no Blackfin toolchain (scripts/bootstrap-toolchain.sh): skipped"
fi

if [[ "${1:-}" == "--device" ]]; then
  # The tests and the benchmark in one parallel run (long tests sharded, tests/CMakeLists.txt), skipping each whose
  # program, simulator and command are the bytes that last passed (tools/check_device.py); --full: all of them.
  say "Blackfin tests and cycle benchmark (simulator, $jobs at a time)"
  # E305: a Mac that sleeps mid-run stops the simulators' clocks and the tests "time out": kept awake while they run.
  awake=()
  if [[ "$(uname)" == Darwin ]] && command -v caffeinate >/dev/null; then
    awake=(caffeinate -i)
  fi
  ${awake[@]+"${awake[@]}"} python3 -I tools/check_device.py build/bfin-sim "$jobs" "${@:2}"
fi

say "all checks passed"
