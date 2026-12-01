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
| 0006-panel-variants.patch | `OP1EMU_PANEL=a|b|c2` answers the firmware's panel probes as that panel variant (A: 8-bit 320x156; B: SSD1963 376x188; C2: 376x188), so TE-BOOT takes that variant's path. Adapted from [Hundekraft/op1emu](https://github.com/Hundekraft/op1emu)'s `macos` branch (MIT). Probes only (E16) |
| 0007-ppi-8bit-packed.patch | The PPI with 8-bit data and packing (variant A's `PPI_CONTROL` 0x008F) sends each 16-bit DMA word as two bytes: the display's line is half as many pixels as `PPI_COUNT` + 1, so variant A's 156 x 320 frames are displayed (E17) |
| 0008-panel-probe-answer.patch | `OP1EMU_PANEL_ANSWER="w0 w1 ..."` replaces the selected variant's probe answer with up to five 16-bit words, to find which bits of the answer the firmware tests (E17) |
| 0009-panel-read-release.patch | The emulated panel stops driving the data lines when the read strobe rises, as a real one does (they read 0 after), so a driver that samples too late fails in the emulator too (E19: it failed on hardware first) |
| 0010-mmr-trace.patch | `OP1EMU_MMR_TRACE=path` logs every core store to the system and core registers (not the GPIO data ports), to diff what two programs set up: how E19 found the PPI's timers (`tools/panel_script.py display`) |
| 0011-pin-trace-port-h.patch | `OP1EMU_PIN_TRACE` also logs port H stores, each only when it differs from the last (TE-BOOT's menu repeats one millions of times): TE-BOOT drives PH9 low first in the panel power-up (E19) |
| 0012-codec-read-and-spi.patch | `OP1EMU_CODEC_READ=hex` sets what the codec at 0x1A answers (a real BF524C answers its reset value, 0x97 for register 0), so TE-BOOT takes its Samsung panel path (E24, E25); and an SPI controller (`src/cpu/spi.{h,cpp}`: master transfers completing at once, SIC interrupt 21), which that path's interrupt-driven panel driver needs. Bytes sent appear as `SPI_TDBR` stores in `OP1EMU_MMR_TRACE` |
| 0013-ppi-continuous-frames.patch | With `PPI_FRAME` 0 (continuous RGB video, the Samsung panel), a displayed frame is as many lines as the DMA sends before it restarts, so TE-BOOT's Samsung menu shows (E25) |
| 0014-audio-wav.patch | `OP1EMU_AUDIO_WAV=path` (with `--headless`) writes what the SPORTs send to the codec as a 16-bit stereo WAV at 44.1 kHz (`gui/audio_output_wav.h`), so an image's sound can be checked without a sound card (E48) |
| 0015-dma4-6-interrupts.patch | DMA channels 4–6 raise their SIC interrupts (17–19, as the BF52x numbers them): upstream binds only channels 0–3, so an image whose audio DMA (channel 4, SPORT0 transmit) interrupts never got the interrupt (E60) |
