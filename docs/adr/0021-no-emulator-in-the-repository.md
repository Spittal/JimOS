# ADR 0021: No emulator in the repository; the emulator gate removed

**Status:** accepted, 2026-12-12. Supersedes ADR 0004's op1emu tier and the emulator gate (SAFETY.md S5).

## Context

ADR 0004 put op1emu between the Blackfin simulator and the unit, and SAFETY.md S5 made every image pass the emulator
gate before it could reach the unit: TE-BOOT's installer installed the exact package on an emulated NAND, blocks 0–3
had to stay unchanged, and the boot ROM booted it for every panel variant, its panel and I²C traffic compared with
TE-BOOT's. That was right while the drivers, the boot path and the storage were being written (E6, E14–E30, E134):
op1emu, with fifteen patches of ours (`patches/op1emu/`), was how the hardware was understood before the unit was
touched.

That stage is over. The core is stable, and development is now modules built on it, fenced from the hardware (the
module ABI, user mode, SAFETY.md S10). The gate cost about 40 s for every new image `jimos run` sent, guarded code
that rarely changes, and needed TE's own firmware (`local/stock/`), which can't be shipped: a fresh clone, a worktree
or a contributor's agent could never run it. The goal now is rapid prototyping an agent can do with no unit and no
person: the host simulator and the Blackfin simulator are that loop, and op1emu could never be part of it.

The owner, 2026-12-12: drop op1emu completely, all the patches with it; when core work touches pins and there is a
real worry, op1emu is available to us, but it isn't packaged in the repository.

## Decision

- **Three tiers:** host (native tests, `jimos-sim`), the Blackfin simulator (`bfin-elf-run`: bit-exactness on the
  real instruction set, cycle estimates), and the unit. op1emu is no longer one.
- **Removed:** `patches/op1emu/`, `scripts/bootstrap-emulator.sh`, every `scripts/emu-*.sh`, `tools/emu_gate.py`,
  `tools/emu_nand_boot.py`, `tools/usbip_read.py`, `tools/panel_script.py`, `tools/twi_trace.py`, the emulator-only
  images (`jimos-emu-nandread`, `jimos-emu-nandwrite`), and `--target emu` from every `jimos` verb. The hello image
  is `jimos-hello`. All of it is in the history before this ADR's commit.
- **No gate.** `jimos run` builds, runs `tools/check_safety.py` and checks the package (S2), then sends.
  `tools/mkpkg.py release` checks the package and copies it to `build/release/`.
- **What still guards the hardware:** `tools/check_safety.py` (which files may reach OTP, NAND, I²C, the pins; the
  allowlist; the panel scripts), the drivers' run-time checks, `tools/mkpkg.py`'s S2 rules, and the owner. A change
  to the panel or I²C start-up is run first on the unit with the owner present, from a cold boot; a change to the
  NAND driver's checks needs the owner's approval (SAFETY.md S3, S8). For either the owner may ask for op1emu, run
  locally from the history's patches.

## Consequences

- Evidence already gathered in op1emu stands: the allowlist, the panel scripts and many comments cite it (E3, E6,
  E15, E25, E134). Their sources name the commit (26495706) and the patches, both in the history.
- The device-free loop is the whole loop: anything an agent builds, it can test with no unit and no TE material.
- What op1emu caught that the simulators can't (driver bugs, boot-path mistakes) is now caught on the unit. That is
  acceptable because those files change rarely, and every such change already needs the owner.
