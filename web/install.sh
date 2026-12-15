#!/bin/sh
# The JimOS SDK, installed: `curl -fsSL https://jimos.biz/install | sh` (docs/modules.md, "Your first module").
#
# Finds the newest release of JimOS on GitHub with an SDK for this computer (jimos-sdk-VERSION-SYSTEM-CPU.tar.gz,
# made by `./jimos sdk package`), downloads it and its .sha256, checks one against the other, unpacks it into
# ~/.jimos/sdk/VERSION and links ~/.local/bin/jimos to its command. It writes nothing outside ~/.jimos and
# ~/.local/bin, and asks for no password. Run it again to update; an older version stays in ~/.jimos/sdk.
#
#   JIMOS_RELEASES   the releases' list to read (default: GitHub's API for Spittal/JimOS)
set -eu

RELEASES=${JIMOS_RELEASES:-https://api.github.com/repos/Spittal/JimOS/releases}
HOME_DIR=${HOME:?jimos install: HOME is not set}
SDKS="$HOME_DIR/.jimos/sdk"
BIN="$HOME_DIR/.local/bin"

say() { printf 'jimos install: %s\n' "$*"; }
fail() { printf 'jimos install: %s\n' "$*" >&2; exit 1; }

command -v curl >/dev/null 2>&1 || fail "needs curl"
command -v tar >/dev/null 2>&1 || fail "needs tar"
if command -v sha256sum >/dev/null 2>&1; then
  sha256() { sha256sum "$1" | cut -d' ' -f1; }
elif command -v shasum >/dev/null 2>&1; then
  sha256() { shasum -a 256 "$1" | cut -d' ' -f1; }
else
  fail "needs sha256sum or shasum to check the download"
fi

# This computer, named as `jimos sdk package` names it (tools/jimos_sdk.py, machine()).
case $(uname -s) in
  Darwin) system=macos ;;
  Linux) system=linux ;;
  *) fail "no SDK is made for $(uname -s) (macOS and Linux only)" ;;
esac
case $(uname -m) in
  arm64 | aarch64) cpu=arm64 ;;
  x86_64 | amd64) cpu=x64 ;;
  *) fail "no SDK is made for a $(uname -m) processor" ;;
esac

# The releases come newest first: the first download for this computer is the newest one.
list=$(curl -fsSL -H 'Accept: application/vnd.github+json' "$RELEASES") || fail "can't read the releases ($RELEASES)"
url=$(printf '%s\n' "$list" | tr ',{}[]' '\n\n\n\n\n' | sed -n 's/.*"browser_download_url": *"\([^"]*\)".*/\1/p' |
  grep "/jimos-sdk-[0-9][0-9.]*-$system-$cpu\.tar\.gz\$" | head -n 1) || true
[ -n "$url" ] || fail "no release has an SDK for $system-$cpu yet (https://github.com/Spittal/JimOS/releases);
  with a JimOS checkout, \`./jimos sdk export DIR\` makes one"
name=${url##*/}
version=${name#jimos-sdk-}
version=${version%-"$system-$cpu".tar.gz}

mkdir -p "$SDKS" "$BIN"
work=$(mktemp -d "$SDKS/.download.XXXXXX")
trap 'rm -rf "$work"' EXIT INT TERM

say "JimOS $version's SDK for $system-$cpu"
curl -fSL --progress-bar -o "$work/$name" "$url" || fail "the download failed ($url)"
curl -fsSL -o "$work/$name.sha256" "$url.sha256" || fail "no checksum beside it ($url.sha256)"
want=$(cut -d' ' -f1 <"$work/$name.sha256")
got=$(sha256 "$work/$name")
[ "$want" = "$got" ] || fail "the download isn't what its checksum says (sha256 $got, not $want): nothing installed"

mkdir "$work/unpacked"
tar -xzf "$work/$name" -C "$work/unpacked"
top="$work/unpacked/${name%.tar.gz}"
[ -x "$top/bin/jimos" ] || fail "$name holds no bin/jimos: nothing installed"
rm -rf "${SDKS:?}/$version"
mv "$top" "$SDKS/$version"
ln -sf "$SDKS/$version/bin/jimos" "$BIN/jimos"
say "installed in $SDKS/$version; $BIN/jimos runs it"

command -v python3 >/dev/null 2>&1 || say "it needs python3: install it, then run jimos"
command -v cc >/dev/null 2>&1 || say "a module's tests need a C compiler (on a Mac: xcode-select --install)"
case ":${PATH:-}:" in
  *":$BIN:"*) say "next: jimos module new hum, then jimos login to publish (jimos --help)" ;;
  *) say "$BIN isn't on your PATH: add  export PATH=\"\$HOME/.local/bin:\$PATH\"  to your shell's profile" ;;
esac
