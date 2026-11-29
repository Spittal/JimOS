#!/usr/bin/env bash
# Build the bfin-elf cross toolchain into .cache/toolchain (git-ignored):
#   binutils  assembler, linker, objcopy, objdump
#   GCC (C)   freestanding compiler + libgcc, no libc
#   sim       GDB's Blackfin instruction simulator (bfin-elf-run), for cycle benches
#
#   scripts/bootstrap-toolchain.sh          build (finished steps are skipped)
#   scripts/bootstrap-toolchain.sh --clean  wipe build dirs and install (keeps downloads)
#
# Two macOS pitfalls, both found and documented by the op1-sdk project:
#   1. the simulator must be compiled at -O0: clang -O2 miscompiles its decoder
#   2. sim/Makefile.in uses a GNU-only sed expression; on BSD sed the module list
#      comes out empty and the simulator's hardware model is missing
set -euo pipefail

BINUTILS=binutils-2.43.1
GCC=gcc-14.2.0
GDB=gdb-16.3

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TC="$ROOT/.cache/toolchain"
SRC="$TC/src"
PREFIX="$TC/bfin"
JOBS="$(sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 8)"
MK=(make MAKEINFO=true)

say() { printf '\n\033[1;36m==> %s\033[0m\n' "$*"; }
die() { printf '\033[1;31merror: %s\033[0m\n' "$*" >&2; exit 1; }

url_of() {
  case $1 in
    binutils-*) echo "https://ftp.gnu.org/gnu/binutils/$1.tar.xz" ;;
    gcc-*)      echo "https://ftp.gnu.org/gnu/gcc/$1/$1.tar.xz" ;;
    gdb-*)      echo "https://ftp.gnu.org/gnu/gdb/$1.tar.xz" ;;
  esac
}
sha_of() {
  case $1 in
    "$BINUTILS") echo 13f74202a3c4c51118b797a39ea4200d3f6cfbe224da6d1d95bb938480132dfd ;;
    "$GCC")      echo a7b39bc69cbf9e25826c5a60ab26477001f7c08d85cec04bc0e29cabed6f3cc9 ;;
    "$GDB")      echo bcfcd095528a987917acf9fff3f1672181694926cc18d609c99d0042c00224c5 ;;
  esac
}

[[ $EUID -ne 0 ]] || die "do not run as root"

if [[ "${1:-}" == "--clean" ]]; then
  rm -rf "$TC/build-binutils" "$TC/build-gcc" "$TC/build-sim" "$PREFIX"
  rm -rf "${SRC:?}/$BINUTILS" "${SRC:?}/$GCC" "${SRC:?}/$GDB"
fi

say "checking prerequisites"
xcode-select -p >/dev/null 2>&1 || die "Xcode command line tools missing: xcode-select --install"
command -v brew >/dev/null || die "Homebrew missing"
for pkg in gmp mpfr libmpc xz; do
  brew list --versions "$pkg" >/dev/null || brew install "$pkg"
done
GMP="$(brew --prefix gmp)"; MPFR="$(brew --prefix mpfr)"; MPC="$(brew --prefix libmpc)"

mkdir -p "$SRC"
for pkg in "$BINUTILS" "$GCC" "$GDB"; do
  tarball="$SRC/$pkg.tar.xz"
  if [[ ! -f "$tarball" ]]; then
    say "downloading $pkg"
    curl -fL --retry 3 -o "$tarball.part" "$(url_of "$pkg")"
    mv "$tarball.part" "$tarball"
  fi
  got="$(shasum -a 256 "$tarball" | cut -d' ' -f1)"
  [[ "$got" == "$(sha_of "$pkg")" ]] || die "$tarball: sha256 mismatch; delete it and re-run"
  [[ -d "$SRC/$pkg" ]] || { say "unpacking $pkg"; tar -xJf "$tarball" -C "$SRC"; }
done

if [[ ! -x "$PREFIX/bin/bfin-elf-ld" ]]; then
  say "building binutils"
  mkdir -p "$TC/build-binutils" && cd "$TC/build-binutils"
  "$SRC/$BINUTILS/configure" --target=bfin-elf --prefix="$PREFIX" --disable-nls --disable-werror \
    --disable-gdb --disable-gdbserver --disable-gprofng --disable-sim --with-system-zlib --without-zstd
  "${MK[@]}" -j"$JOBS" all-binutils all-gas all-ld
  "${MK[@]}" install-binutils install-gas install-ld
fi
export PATH="$PREFIX/bin:$PATH"

if [[ ! -x "$PREFIX/bin/bfin-elf-gcc" ]] || [[ -z "$(find "$PREFIX/lib/gcc/bfin-elf" -name libgcc.a 2>/dev/null)" ]]; then
  say "building gcc (the long step)"
  mkdir -p "$TC/build-gcc" && cd "$TC/build-gcc"
  [[ -f Makefile ]] || "$SRC/$GCC/configure" --target=bfin-elf --prefix="$PREFIX" --enable-languages=c \
    --disable-nls --disable-werror --disable-multilib --disable-shared --disable-threads --disable-lto \
    --disable-plugin --disable-libssp --disable-libquadmath --disable-libgomp --disable-libatomic \
    --without-headers --with-newlib --with-gmp="$GMP" --with-mpfr="$MPFR" --with-mpc="$MPC" \
    --with-system-zlib --without-zstd
  "${MK[@]}" -j"$JOBS" all-gcc && "${MK[@]}" install-gcc
  "${MK[@]}" -j"$JOBS" all-target-libgcc && "${MK[@]}" install-target-libgcc
fi

if [[ ! -x "$PREFIX/bin/bfin-elf-run" ]]; then
  say "building the Blackfin simulator (-O0, see header)"
  python3 -I - "$SRC/$GDB/sim/Makefile.in" <<'PY'
import sys
path = sys.argv[1]
text = open(path).read()
old = "sed -n -e '/^sim_install_/{s/^\\(sim_install_[a-z_0-9A-Z]*\\).*/\\1/;p}'"
new = "sed -n -e '/^sim_install_/s/^\\(sim_install_[a-z_0-9A-Z]*\\).*/\\1/p'"
if old in text:
    open(path, "w").write(text.replace(old, new))
PY
  mkdir -p "$TC/build-sim" && cd "$TC/build-sim"
  [[ -f Makefile ]] || "$SRC/$GDB/configure" --target=bfin-elf --prefix="$PREFIX" --disable-nls --disable-werror \
    --with-system-zlib --without-zstd --with-gmp="$GMP" --with-mpfr="$MPFR" \
    --disable-binutils --disable-ld --disable-gas --disable-gprof --disable-gprofng --without-python \
    --without-guile --disable-tui --with-expat=no --disable-gdb
  "${MK[@]}" -j"$JOBS" CFLAGS="-g -O0" all-sim && "${MK[@]}" install-sim
fi

say "verifying"
for t in as ld gcc objcopy objdump nm run; do
  [[ -x "$PREFIX/bin/bfin-elf-$t" ]] || die "missing $PREFIX/bin/bfin-elf-$t"
done
"$PREFIX/bin/bfin-elf-gcc" --version | head -1
say "toolchain ready: $PREFIX/bin"
