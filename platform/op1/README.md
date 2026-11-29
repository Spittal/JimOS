# platform/op1: the device

M2: the device platform, developed in op1emu. What exists:

- `twi_allowlist.def`: every I²C write the device platform may ever make
  (SAFETY.md, rule S4). The guarded driver, `twi.c`, is the only code that
  touches the I²C controller, and it refuses anything not in this list.
- `panel_sequence.def`: the only panel controller writes the device platform
  may ever make, in order (SAFETY.md, rule S8), from TE-BOOT's own sequence.
  One script per panel variant (the default 400x200 panel and variant A,
  320x156), each TE-BOOT's whole panel bus traffic for it, generated from a
  pin-level trace (`tools/panel_script.py`). The guarded driver, `panel.c`,
  plays exactly these, switching script where TE-BOOT's probe names the
  variant; `twi.c`, the guarded I²C driver, sends only allowlisted writes.
  `scripts/emu-panel-check.sh` checks in op1emu that an image's traffic on
  both buses equals TE-BOOT's for each variant (M2.1, E16, E17).
- **Emulator-only images** (E14): `op1.ld` (memory layout), `src/crt0.S`,
  `src/op1_display.c` (sends PPI frames as TE-BOOT does, at the variant's size) and
  `src/hello.c`, built as `build/bfin-sim/platform/op1/jimos-emu-hello.ldr`
  by `tools/mkldr.py`. The hello image powers up the panel with `panel.c`
  first (M2.1), and sends no frame if its script stopped. Never flash them: the emulator gate (S5) and the first-flash
  checklist (S7) come first. Run one in op1emu:

  ```sh
  .cache/op1emu/build/op1emu some.nand build/bfin-sim/platform/op1/jimos-emu-hello.ldr --nand-snapshot
  ```
