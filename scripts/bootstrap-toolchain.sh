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
# Configured for a neutral prefix, from relative source paths, without debug information, and installed through
# DESTDIR: GCC and binutils find their parts relative to themselves, and no path of this computer's is written into
# the binaries the module SDK carries (tools/jimos_sdk.py, package)
CONFIGURED=/opt/jimos-bfin
STAGE="$TC/stage"
export CFLAGS="-O2" CXXFLAGS="-O2"

say() { printf '\n\033[1;36m==> %s\033[0m\n' "$*"; }
die() { printf '\033[1;31merror: %s\033[0m\n' "$*" >&2; exit 1; }
staged() { mkdir -p "$PREFIX" && cp -R "$STAGE$CONFIGURED/." "$PREFIX/" && rm -rf "$STAGE"; }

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
  rm -rf "$TC/build-binutils" "$TC/build-gcc" "$TC/build-sim" "$PREFIX" "$STAGE"
  rm -rf "${SRC:?}/$BINUTILS" "${SRC:?}/$GCC" "${SRC:?}/$GDB"
fi

say "checking prerequisites"
if [[ "$(uname -s)" == Darwin ]]; then
  xcode-select -p >/dev/null 2>&1 || die "Xcode command line tools missing: xcode-select --install"
  # The oldest macOS the binaries run on: the module SDK carries this toolchain (tools/jimos_sdk.py, package)
  export MACOSX_DEPLOYMENT_TARGET=13.0
fi
for tool in curl tar make cc; do command -v "$tool" >/dev/null || die "$tool missing"; done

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
# GMP, MPFR and MPC built inside GCC and linked into it statically (GCC's own script, its pinned versions and
# checksums): the compiler then needs no library of this computer's, so the module SDK can carry it
if [[ ! -e "$SRC/$GCC/gmp" ]]; then
  say "downloading GCC's prerequisites"
  (cd "$SRC/$GCC" && ./contrib/download_prerequisites --no-isl)
fi

if [[ ! -x "$PREFIX/bin/bfin-elf-ld" ]]; then
  say "building binutils"
  mkdir -p "$TC/build-binutils" && cd "$TC/build-binutils"
  "../src/$BINUTILS/configure" --target=bfin-elf --prefix="$CONFIGURED" --disable-nls --disable-werror \
    --disable-gdb --disable-gdbserver --disable-gprofng --disable-sim --with-system-zlib --without-zstd
  "${MK[@]}" -j"$JOBS" all-binutils all-gas all-ld
  "${MK[@]}" DESTDIR="$STAGE" install-binutils install-gas install-ld && staged
fi
export PATH="$PREFIX/bin:$PATH"

if [[ ! -x "$PREFIX/bin/bfin-elf-gcc" ]] || [[ -z "$(find "$PREFIX/lib/gcc/bfin-elf" -name libgcc.a 2>/dev/null)" ]]; then
  say "building gcc (the long step)"
  mkdir -p "$TC/build-gcc" && cd "$TC/build-gcc"
  [[ -f Makefile ]] || "../src/$GCC/configure" --target=bfin-elf --prefix="$CONFIGURED" --enable-languages=c \
    --disable-nls --disable-werror --disable-multilib --disable-shared --disable-threads --disable-lto \
    --disable-plugin --disable-libssp --disable-libquadmath --disable-libgomp --disable-libatomic \
    --without-headers --with-newlib --with-system-zlib --without-zstd
  "${MK[@]}" -j"$JOBS" all-gcc && "${MK[@]}" -j"$JOBS" all-target-libgcc
  "${MK[@]}" DESTDIR="$STAGE" install-gcc install-target-libgcc && staged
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
  [[ -f Makefile ]] || "../src/$GDB/configure" --target=bfin-elf --prefix="$CONFIGURED" --disable-nls --disable-werror \
    --with-system-zlib --without-zstd \
    --disable-binutils --disable-ld --disable-gas --disable-gprof --disable-gprofng --without-python \
    --without-guile --disable-tui --with-expat=no --disable-gdb
  "${MK[@]}" -j"$JOBS" CFLAGS="-O0" all-sim && "${MK[@]}" DESTDIR="$STAGE" install-sim && staged
fi

say "verifying"
for t in as ld gcc objcopy objdump nm run; do
  [[ -x "$PREFIX/bin/bfin-elf-$t" ]] || die "missing $PREFIX/bin/bfin-elf-$t"
done
"$PREFIX/bin/bfin-elf-gcc" --version | head -1
say "toolchain ready: $PREFIX/bin"
