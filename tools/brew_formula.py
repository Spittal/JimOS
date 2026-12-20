#!/usr/bin/env python3
"""The Homebrew formula for the SDK (`brew install spittal/jimos/jimos`), written from a release's packages.

  python3 -I tools/brew_formula.py VERSION DIR > Formula/jimos.rb

DIR holds the release's `jimos-sdk-VERSION-SYSTEM-CPU.tar.gz.sha256` files (`jimos sdk package` writes them); the
formula points at the packages attached to the GitHub release `vVERSION`. The release workflow
(.github/workflows/release.yml) runs this and pushes the result to the tap, github.com/Spittal/homebrew-jimos.
Apple silicon and Linux (x64, arm64) only; Windows is not a Homebrew system.
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

RELEASES = "https://github.com/Spittal/JimOS/releases/download"
# (Homebrew's block, its CPU block, the package's name's end)
PLATFORMS = [("on_macos", "on_arm", "macos-arm64"), ("on_linux", "on_intel", "linux-x64"),
             ("on_linux", "on_arm", "linux-arm64")]


def digests(version: str, folder: Path) -> dict[str, str]:
    out = {}
    for _, _, machine in PLATFORMS:
        name = f"jimos-sdk-{version}-{machine}.tar.gz"
        path = folder / f"{name}.sha256"
        if not path.is_file():
            raise SystemExit(f"brew_formula: {path} missing: every platform's package goes in one release")
        digest = path.read_text().split()[0]
        if not re.fullmatch(r"[0-9a-f]{64}", digest):
            raise SystemExit(f"brew_formula: {path}: not a sha256")
        out[machine] = digest
    return out


def formula(version: str, sums: dict[str, str]) -> str:
    def package(cpu: str, machine: str, indent: str) -> str:
        return (f"{indent}{cpu} do\n"
                f'{indent}  url "{RELEASES}/v{version}/jimos-sdk-{version}-{machine}.tar.gz"\n'
                f'{indent}  sha256 "{sums[machine]}"\n'
                f"{indent}end\n")

    linux = "".join(package(cpu, m, "    ") for system, cpu, m in PLATFORMS if system == "on_linux")
    return f'''# Written by tools/brew_formula.py in github.com/Spittal/JimOS at each release: edit that, not this.
class Jimos < Formula
  desc "SDK for JimOS modules: build, test, play and publish them"
  homepage "https://jimos.biz"
  version "{version}"
  # JimOS is MIT; the bfin-elf toolchain it carries is GPL-3.0 (its source is attached to each release)
  license all_of: ["MIT", "GPL-3.0-or-later"]

  on_macos do
    depends_on arch: :arm64
{package("on_arm", "macos-arm64", "    ")}  end

  on_linux do
{linux}  end

  depends_on "sdl2"  # the window: `jimos watch`, `jimos sim --watch`
  uses_from_macos "python"

  def install
    libexec.install Dir["*"]
    bin.install_symlink libexec/"bin/jimos"
  end

  test do
    assert_match "jimos {version}", shell_output("#{{bin}}/jimos --version")
    system bin/"jimos", "module", "new", "hello", testpath/"hello", "--namespace", "com.example"
    system bin/"jimos", "module", "build", testpath/"hello"
  end
end
'''


def main(args: list[str]) -> int:
    if len(args) != 2:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    version, folder = args[0], Path(args[1])
    if not re.fullmatch(r"\d+\.\d+\.\d+", version):
        raise SystemExit(f"brew_formula: {version}: not a version (MAJOR.MINOR.PATCH)")
    sys.stdout.write(formula(version, digests(version, folder)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
