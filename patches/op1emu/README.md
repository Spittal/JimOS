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
| 0005-pin-trace.patch | `OP1EMU_PIN_TRACE=path` logs every core load and store to GPIO ports F and G, the pin function registers and the TWI controller, with the guest cycle: the panel controller's bit-banged bus at the pin level, and how the I²C controller is driven (M2.1, SAFETY.md S8 and S4; `tools/panel_script.py`, `scripts/emu-panel-check.sh`) |
| 0006-panel-variants.patch | `OP1EMU_PANEL=a|b|c2` answers the firmware's panel probes as that panel variant (A: 8-bit 320x156; B: SSD1963 376x188; C2: 376x188), so TE-BOOT takes that variant's path. Adapted from [Hundekraft/op1emu](https://github.com/Hundekraft/op1emu)'s `macos` branch (MIT). Probes only: op1emu still shows 16-bit PPI frames, so variant A's 8-bit frames are not displayed (E16) |
