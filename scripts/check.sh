#!/usr/bin/env bash
# Everything CI checks, runnable locally, in two tiers.
#
#   scripts/check.sh            about 2 s: safety, layering, tables, the Mac build and tests, the Blackfin build.
#                               Before every commit.
#   scripts/check.sh --device   also the Blackfin tests in GDB's simulator and the cycle benchmark, in one parallel
#                               run, only those whose compiled program changed since they last passed (the simulator
#                               is deterministic: the same bytes, the same result): when core/ or modules/ change, and
#                               before a release. They never exercise the drivers (platform/op1).
#   scripts/check.sh --device --full   every one of them (about 130 s on 14 cores): at milestones.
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
  python3 -I tools/check_device.py build/bfin-sim "$jobs" ${2:-}
fi

say "all checks passed"
