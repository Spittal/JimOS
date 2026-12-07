# USB high speed, the screen stream, and recording video

**Status:** planned 2026-12-05; the order of the work, with USB audio, is in
[usb-audio.md](usb-audio.md#the-implementation-plan-2026-12-07-with-high-speed) (2026-12-07). The owner: support USB high speed, so the unit can stream its screen and its audio
live; the first use is `jimos record`, a video of a session (the screen where the OP-1's screen sits, the sound, the
keys being pressed).

## Why high speed

JimOS runs the BF524's USB at full speed (12 Mbit/s, `platform/op1/src/usb.c`), a choice made in E30 so that no host
asks for a device qualifier. At full speed the screenshot request (E64) gives about 3 frames a second, and the
planned USB audio ([usb-audio.md](usb-audio.md)) has to share about 1 MB/s with everything else. High speed
(480 Mbit/s) takes that limit away for the screen, audio both ways, MIDI and the developer commands at once.

## What we know, and what we don't

- **The processor has it:** "USB 2.0 high speed on-the-go (OTG) with integrated PHY" (BF52x data sheet, p. 1);
  transfers at 480 Mbps (HRM ch. 26). `USB_POWER` HS_ENABLE (bit 5) makes the controller negotiate high speed at
  reset, and is 1 by default; HS_MODE (bit 4, read-only) says whether it did (HRM p. 26-98).
- **TE-BOOT asks for it:** E30's trace in op1emu shows `USB_POWER` 0x20 then 0x60: HS_ENABLE, then SOFT_CONN.
- **The connector is no limit:** Mini-B is a USB 2.0 connector; high speed depends on the PHY and the board's
  routing, not the plug.
- **Not yet seen on the unit.** op1emu doesn't model the link, and no one has seen this OP-1 come up at high speed.
  High speed is more sensitive to the board than full speed. Step 1 settles it before anything depends on it.

## Constraints from the manuals

- **Endpoint FIFOs** (HRM Table 26-1, p. 26-7): endpoint 0, 64 bytes; 1–4, 128 bytes; 5–7, 1024 bytes, each
  direction. A high-speed bulk endpoint must have 512-byte packets (USB 2.0 §5.8.3), so bulk at high speed fits only
  endpoints 5–7 (double-buffered at 512). MIDI's bulk endpoint 1 (E128) can't stay as it is.
- **A proposed map at high speed** (to be checked against the class specifications before it's built):

  | Endpoint | Use |
  |---|---|
  | 0 | control: the developer commands, unchanged |
  | 5 | MIDI, bulk IN and OUT, 512 |
  | 6 | audio, isochronous IN (to the computer) and OUT (from it) |
  | 7 | the screen stream, bulk IN, 512 |
  | 1–4 | small ones: audio's feedback endpoint (isochronous, a few bytes) |

  At full speed the same descriptors work with 64-byte packets, so a USB 1.1 hub or port still gets a working device.
- **Anomaly 05000483** (silicon 0.2, the unit's): with several endpoints enabled, a core read from an endpoint FIFO
  can be corrupted if it's interrupted by code reading another FIFO, or issued in a conditional branch's shadow. The
  workarounds: USB DMA for FIFO reads, or interrupts off around them and three NOPs after a branch. It applies already
  (MIDI is endpoint 1 beside endpoint 0), so step 2 audits the MIDI receive path.

## Steps

1. **Evidence: does the unit negotiate high speed?** Reads only.
   - The owner, in TE-BOOT's upload mode (COM at power-on): `system_profiler SPUSBDataType` on the Mac shows the
     "OP-1 Disk"'s speed ("Up to 480 Mb/s").
   - A RAM run of jimos-os that logs `USB_POWER`'s HS_MODE after reset, with HS_ENABLE set (the self-restarting test
     image's pattern, E128), the device answering GET_DESCRIPTOR(device qualifier).
2. **Anomaly 05000483:** audit `usb.c`'s FIFO reads; apply a workaround; prefer the USB DMA for the new endpoints.
3. **High speed in the driver:** HS_ENABLE; the device qualifier and other-speed configuration descriptors; packet
   sizes chosen by the negotiated speed; MIDI moved to endpoint 5. Proved in op1emu as far as its USB/IP allows, then
   on the unit from RAM. The developer commands (endpoint 0) unchanged throughout. A fallback stays: full speed when
   HS_MODE is 0.
4. **The screen stream** (endpoint 7). The display already checksums its 32-wide blocks and copies only those that
   changed (E89): the stream sends those same blocks, as they're copied, with the frame's time. Whole frames (no
   mixing two frames, as E64's screenshot can), only the changed pixels, and no scattered reads of SDRAM beside the
   video (E40). Off the audio path; a frame the stream can't send waits or drops, never stalls the screen. The log
   says when E89's frame pacing slowed the frames, so a video's gaps are explained.
5. **USB audio** at high speed ([usb-audio.md](usb-audio.md), steps 1–3), on endpoint 6.
6. **`jimos record OUT.mp4`:** the screen, scaled with sharp pixels, where the screen sits on a picture of an OP-1
   (the owner's own photo of the unit, or an original drawing; never TE's artwork); the keys and encoders lit while
   pressed; the sound; muxed with ffmpeg.
   - **In the simulator first** (no hardware): `jimos record` with `--do` or a session script, the frames and the
     audio from `jimos-sim`'s virtual clock (`--wav`), so picture and sound line up exactly.
   - **From the unit**, live: the screen stream, the audio, and the input events, each timestamped against USB's
     frames.
   - **From the unit, replayed:** the input events recorded on the unit and played back in the simulator with the
     unit's store (`jimos backup`), rendered offline. Needs the simulator's sound checked against the unit's on the
     same input first; the mic, line, accelerometer and volume knob would have to be recorded too.

Step 6's simulator version needs none of the others and can be built first.
