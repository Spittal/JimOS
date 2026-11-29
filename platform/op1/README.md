# platform/op1: the device

Nothing here runs yet; booting on hardware is M2 and starts with experiment E6
(docs/experiments). What exists already is the safety boundary for it:

- `twi_allowlist.def`: every I²C write the device platform may ever make
  (SAFETY.md, rule S4). The guarded driver, `twi.c`, will be the only code that
  touches the I²C controller, and it will refuse anything not in this list.
