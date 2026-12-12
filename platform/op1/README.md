# platform/op1: the device

The device platform. What exists:

- `twi_allowlist.def`: every I²C write the device platform may ever make
  (SAFETY.md, rule S4). The guarded driver, `twi.c`, is the only code that
  touches the I²C controller, and it refuses anything not in this list.
- `panel_sequence.def`: the only panel controller writes the device platform
  may ever make, in order (SAFETY.md, rule S8), from TE-BOOT's own sequence.
  One script per panel variant (the default 400x200 panel and variant A,
  320x156), each TE-BOOT's whole panel bus traffic for it, generated from a
  pin-level trace of TE-BOOT in op1emu (M2.1; ADR 0021). The guarded driver, `panel.c`,
  plays exactly these, switching script where TE-BOOT's probe names the
  variant; `twi.c`, the guarded I²C driver, sends only allowlisted writes.
  `tools/check_safety.py` checks both files; a change to how they are played
  is checked on the unit with the owner (SAFETY.md S8).
- **The hello image** (E14): `op1.ld` (memory layout), `src/crt0.S`,
  `src/op1_display.c` (sends PPI frames as TE-BOOT does, at the variant's size) and
  `src/hello.c`, built as `build/bfin-sim/platform/op1/jimos-hello.ldr`
  by `tools/mkldr.py`. It powers up the panel with `panel.c` first (M2.1),
  and sends no frame if its script stopped. The first-flash checklist (S7)
  comes before it reaches a unit.
