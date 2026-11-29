# Patches to op1emu

Applied in order by `scripts/bootstrap-emulator.sh` on top of the pinned commit.
Keep each patch small and upstreamable; offer generally useful ones to
https://github.com/op1emu/op1emu.

| Patch | Purpose |
|---|---|
| 0001-twi-bus-trace.patch | `OP1EMU_TWI_TRACE=path` logs every I²C transfer (experiment E3, SAFETY.md S4) |
| 0002-display-and-nand-trace.patch | `OP1EMU_DISPLAY_TRACE=path` logs panel controller bus writes, PPI setup and PPI DMA rows; `OP1EMU_NAND_TRACE=path` logs NAND commands and page reads (E6, E14, [display.md](../../docs/hardware/display.md)) |
