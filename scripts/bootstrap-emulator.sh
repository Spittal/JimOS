#!/usr/bin/env bash
# Fetch and build the op1emu emulator (MIT, https://github.com/op1emu/op1emu)
# at a pinned commit, into .cache/op1emu (git-ignored, never vendored).
#
#   scripts/bootstrap-emulator.sh          clone if needed, build, run its smoke test
#   scripts/bootstrap-emulator.sh --clean  rebuild from scratch (keeps the clone)
#
# Pinning: the emulator is a test instrument. Bump OP1EMU_COMMIT deliberately,
# in its own commit, after the emulator test suite passes on the new version.
set -euo pipefail

OP1EMU_URL="https://github.com/op1emu/op1emu.git"
OP1EMU_COMMIT="264957068266078e5da1d6d298a6e900375aab47"   # 2026-11-03

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DEST="$ROOT/.cache/op1emu"

say() { printf '\n\033[1;36m==> %s\033[0m\n' "$*"; }
die() { printf '\033[1;31merror: %s\033[0m\n' "$*" >&2; exit 1; }

[[ $EUID -ne 0 ]] || die "do not run as root"
for tool in git cmake ninja; do
  command -v "$tool" >/dev/null || die "$tool missing (macOS: brew install cmake ninja llvm@15)"
done

LLVM_DIR="${LLVM_DIR:-}"
if [[ -z "$LLVM_DIR" ]] && command -v brew >/dev/null; then
  LLVM_DIR="$(brew --prefix llvm@15 2>/dev/null)/lib/cmake/llvm"
fi
[[ -d "$LLVM_DIR" ]] || die "LLVM 15 CMake config not found; set LLVM_DIR (brew install llvm@15)"

if [[ ! -d "$DEST/.git" ]]; then
  say "cloning op1emu"
  mkdir -p "$(dirname "$DEST")"
  git clone --quiet "$OP1EMU_URL" "$DEST"
fi

say "checking out pinned commit ${OP1EMU_COMMIT:0:12}"
git -C "$DEST" fetch --quiet origin
git -C "$DEST" checkout --quiet --detach "$OP1EMU_COMMIT"
git -C "$DEST" submodule update --init --recursive --quiet

# Our instrumentation patches (patches/op1emu/*.patch), applied on a clean tree
# so the build always equals pinned upstream + exactly these patches.
git -C "$DEST" reset --quiet --hard
git -C "$DEST" clean -fdq -e build   # files earlier patches added (reset keeps untracked files)
for patch in "$ROOT"/patches/op1emu/*.patch; do
  [[ -e "$patch" ]] || continue
  say "applying $(basename "$patch")"
  git -C "$DEST" apply "$patch"
done

if [[ "${1:-}" == "--clean" ]]; then
  rm -rf "$DEST/build"
fi

say "configuring"
cmake -S "$DEST" -B "$DEST/build" -GNinja -DCMAKE_BUILD_TYPE=Release \
  -DLLVM_DIR="$LLVM_DIR" -DOP1_BUILD_HEADLESS_TESTS=ON

say "building (the first build generates JIT stencils and takes several minutes)"
cmake --build "$DEST/build" --target op1emu ldrdump

say "running the emulator's synthetic-LDR smoke test"
python3 "$DEST/tests/ldr_smoke.py" "$DEST/build/op1emu" "$DEST/build/ldrdump"

say "emulator ready: $DEST/build/op1emu"
