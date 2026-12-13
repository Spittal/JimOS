#!/usr/bin/env bash
# The checks, in tiers. There is no CI: this script, run here, is the gate.
#
#   scripts/check.sh            before every commit: the core's checks, always, and anything else only when what it
#                               reads changed since it last passed (tools/check_changed.py).
#                               Always: the safety scan, layering, the generated tables, the Mac build, the core's C
#                               tests and sessions (on the test modules), every manifest against its module, the
#                               Blackfin build, the export table, the L1 budget, the stack.
#                               When changed: a module's own tests and sessions (its folder), the scaffold's tests
#                               and the SDK alone
#                               (the tools, the core, the simulator), the safety scanner's self-test and the unit's
#                               claim's tests (their tools), the module author's commands.
#   scripts/check.sh --device   also the core's Blackfin tests in GDB's simulator and the cycle benchmark, in one
#                               parallel run, only those whose compiled program changed since they last passed (the
#                               simulator is deterministic: the same bytes, the same result): when core/ changes, and
#                               before a release. The run is the core's: its tests, its benchmarks, the test modules
#                               (tests/modules). No module's own test is in it (`jimos module test DIR --device`).
#                               They never exercise the drivers (platform/op1). 15 s with none to run; about 40 s
#                               after a change to core/ (every program links it).
#   scripts/check.sh --device --full   every one of the core's Blackfin programs again, changed or not.
#   scripts/check.sh --all      everything, changed or not: every module's tests and sessions, the scaffold's, the
#                               tools' self-tests, and the Blackfin run whole with every module's own tests (--device
#                               --full --modules; minutes): at milestones and before a release. A change to the core
#                               that breaks one module's test is found here, not at the commit (the owner,
#                               2026-12-12).
#
# A Mac is kept awake for the whole run (caffeinate): one that sleeps mid-run stops the tests' clocks and they "time
# out" (E305, E407).
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

if [[ -z "${JIM_CHECK_AWAKE:-}" && "$(uname)" == Darwin ]] && command -v caffeinate >/dev/null; then
  JIM_CHECK_AWAKE=1 exec caffeinate -i "$0" "$@"
fi

device=0 all=0 device_args=()
for arg in "$@"; do
  case "$arg" in
    --device) device=1 ;;
    --full|--modules) device_args+=("$arg") ;;
    --all) all=1 device=1 device_args=(--full --modules) ;;
    *) echo "usage: scripts/check.sh [--device [--full] [--modules]] [--all]" >&2; exit 2 ;;
  esac
done

say() { printf '\n\033[1;36m==> %s\033[0m\n' "$*"; }
jobs=$(sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 4)
# A check that runs only when what it reads changed since it last passed: when_changed NAME PATH... -- COMMAND...
when_changed() { python3 -I tools/check_changed.py run "$@"; }
if (( all )); then
  python3 -I tools/check_changed.py forget
fi

say "safety rules (SAFETY.md)"
when_changed safety-self-test tools/check_safety.py -- python3 -I tools/check_safety.py --self-test
python3 -I tools/check_safety.py

say "module layering (docs/architecture.md)"
python3 -I tools/check_layers.py

say "the unit's claim (docs/parallel.md)"
when_changed device-lock tools/test_device_lock.py tools/device_lock.py tools/jimos.py -- \
  python3 -I tools/test_device_lock.py
when_changed jimos-usb tools/test_jimos_usb.py tools/op1_usb.py tools/device_lock.py tools/jimos.py -- \
  python3 -I tools/test_jimos_usb.py

say "generated tables are current"
python3 -I tools/gen_tables.py --check
python3 -I tools/gen_logo.py --check

say "host build"
cmake --preset host >/dev/null
cmake --build --preset host

say "the core's tests and sessions (on the test modules)"
ctest --preset host -j "$jobs" -LE '^(module:.*|scaffold)$'

say "each changed module's own tests and sessions (its folder; --all: every module's)"
changed=$(python3 -I tools/check_changed.py modules)
if [[ -n "$changed" ]]; then
  echo "changed since their tests last passed:" $changed
  ctest --preset host -j "$jobs" -L "^module:($(echo $changed | tr ' ' '|'))\$"
  python3 -I tools/check_changed.py passed
else
  echo "no module's folder changed since its tests last passed: none run"
fi

say "the scaffold: jimos module new for every type, built, tested, used in the simulator"
when_changed scaffold tools tests/test_module_scaffold.py tests/support tests/modules cmake core platform/sim \
  platform/host CMakeLists.txt -- ctest --preset host -j "$jobs" -L '^scaffold$'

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
  when_changed sdk-alone tools tests/support tests/modules cmake core platform/sim platform/host CMakeLists.txt \
    modules/metronome -- python3 -I tools/jimos_sdk.py check
  say "the module author's commands, run for real (E322; about 5 s, skipped when nothing they read changed)"
  if (( device )); then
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

if (( device )); then
  # The tests and the benchmark in one parallel run (long tests sharded, tests/CMakeLists.txt), skipping each whose
  # program, simulator and command are the bytes that last passed (tools/check_device.py); --full: all of them.
  say "Blackfin tests and cycle benchmark (simulator, $jobs at a time)"
  python3 -I tools/check_device.py build/bfin-sim "$jobs" ${device_args[@]+"${device_args[@]}"}
fi

say "all checks passed"
