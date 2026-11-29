# Patches to op1emu

Applied in order by `scripts/bootstrap-emulator.sh` on top of the pinned commit.
Keep each patch small and upstreamable; offer generally useful ones to
https://github.com/op1emu/op1emu.

| Patch | Purpose |
|---|---|
| 0001-twi-bus-trace.patch | `OP1EMU_TWI_TRACE=path` logs every I²C transfer (experiment E3, SAFETY.md S4) |
| 0002-display-and-nand-trace.patch | `OP1EMU_DISPLAY_TRACE=path` logs panel controller bus writes, PPI setup and PPI DMA rows; `OP1EMU_NAND_TRACE=path` logs NAND commands and page reads (E6, E14, [display.md](../../docs/hardware/display.md)) |
| 0003-otp-read-trace-and-fake-key.patch | `OP1EMU_OTP_TRACE=path` logs which OTP pages the guest reads; `OP1EMU_OTP_FAKE_KEY=1` fills the synthetic OTP's pages 0xD0-0xDF with a made-up pattern (E6). Emulator only: nothing here relates to a real device's OTP |
| 0004-upload-hook.patch | `OP1EMU_UPLOAD_PACKAGE=path` (`OP1EMU_UPLOAD_FORCE=1` for TE's force flag) makes the stock TE-BOOT v2.30, host-loaded, run its own package installer on that file instead of a USB upload: selects "1. Upload firmware", skips the USB disk setup, then calls TE-BOOT's YAFFS2 mount, installer (`0xefca`) and unmount. Its directory scan, and with it the KEY-file/OTP path, never runs (E15). Hard-coded to that TE-BOOT build's addresses |
