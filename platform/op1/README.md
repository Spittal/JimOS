# platform/op1: the device

M2: the device platform, developed in op1emu. What exists:

- `twi_allowlist.def`: every I²C write the device platform may ever make
  (SAFETY.md, rule S4). The guarded driver, `twi.c`, is the only code that
  touches the I²C controller, and it refuses anything not in this list.
- `panel_sequence.def`: the only panel controller writes the device platform
  may ever make, in order (SAFETY.md, rule S8), from TE-BOOT's own sequence.
  It is TE-BOOT's whole panel bus traffic, generated from a pin-level trace
  (`tools/panel_script.py`). The guarded driver, `panel.c`, plays exactly
  this; `twi.c`, the guarded I²C driver, sends only allowlisted writes.
  `scripts/emu-panel-check.sh` checks in op1emu that an image's traffic on
  both buses equals TE-BOOT's (M2.1).
- **Emulator-only images** (E14): `op1.ld` (memory layout), `src/crt0.S`,
  `src/op1_display.c` (streams PPI frames as TE-BOOT does) and
  `src/hello.c`, built as `build/bfin-sim/platform/op1/jimos-emu-hello.ldr`
  by `tools/mkldr.py`. The hello image powers up the panel with `panel.c`
  first (M2.1). Never flash them: the emulator gate (S5) and the first-flash
  checklist (S7) come first. Run one in op1emu:

  ```sh
  .cache/op1emu/build/op1emu some.nand build/bfin-sim/platform/op1/jimos-emu-hello.ldr --nand-snapshot
  ```
