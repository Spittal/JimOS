# platform/op1: the device

Booting on hardware is M2 and waits on experiment E6 (docs/experiments). What
exists:

- `twi_allowlist.def`: every I²C write the device platform may ever make
  (SAFETY.md, rule S4). The guarded driver, `twi.c`, will be the only code that
  touches the I²C controller, and it will refuse anything not in this list.
- `panel_sequence.def`: the only panel controller writes the device platform
  may ever make, in order (SAFETY.md, rule S8), from TE-BOOT's own sequence.
  The guarded driver, `panel.c` (not yet written), will replay exactly this.
- **Emulator-only images** (E14): `op1.ld` (memory layout), `src/crt0.S`,
  `src/op1_display.c` (streams PPI frames as TE-BOOT does) and
  `src/hello.c`, built as `build/bfin-sim/platform/op1/jimos-emu-hello.ldr`
  by `tools/mkldr.py`. They send no panel controller or I²C writes, so they
  cannot drive a real panel: never flash them. Run one in op1emu:

  ```sh
  .cache/op1emu/build/op1emu some.nand build/bfin-sim/platform/op1/jimos-emu-hello.ldr --nand-snapshot
  ```
