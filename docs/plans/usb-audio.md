# USB audio, and syncing to other gear (M7)

**Status:** planned 2026-12-03; the implementation plan below, with high speed (2026-12-07, the owner: "plan one and
five and then implement"). The owner: "USB audio... keep in mind things like Ableton Link and stuff should be
considered, not necessarily supported but can be added with a utility module".

## What the OP-1 has

- **USB:** the BF524's own controller (a Mentor USB OTG core), full speed (12 Mbit/s) as JimOS runs it.
  - Endpoint 0 serves the developer commands; endpoint 1 serves MIDI (E128).
  - Endpoints 5-7 have 1024-byte FIFOs (HRM Table 26-1), the ones for isochronous audio.
- **Audio:** 44.1 kHz from the codec's own crystal (16.9344 MHz, E44), so not locked to USB's 1 kHz frames. The two
  clocks drift apart by a few parts per million; whichever side follows has to adapt.
- **The stock firmware** is a composite device: "OP-1 Midi", audio in and out, "OP-1 Disk".

## USB audio: the steps

At high speed, audio moves to endpoint 6 and MIDI to endpoint 5: see [usb-high-speed.md](usb-high-speed.md) (the
endpoint map, and anomaly 05000483, which applies to MIDI already).

1. **OP-1 to computer** (record the OP-1 in a DAW). A USB Audio Class 1 streaming interface beside MIDI: isochronous
   IN on endpoint 5, 16-bit stereo, 44.1 kHz, asynchronous (the OP-1's clock is the master).
   - Each 1 ms frame carries 44 or 45 frames, as the OP-1's clock has made them. The computer follows; no feedback
     endpoint is needed for IN.
   - The source: the master after its effects (what the album records), from the audio path into a ring the USB poll
     drains.
   - Cost: one copy per frame, in the main loop's USB poll.
2. **Computer to OP-1** (the OP-1 as a sound card, or the DAW into the tape).
   - Isochronous OUT on endpoint 6, asynchronous with a feedback endpoint telling the computer the OP-1's real rate
     (10.14 format, from the codec's frames counted against USB frames).
   - It arrives as the input source "usb", beside mic and line (the input pop-up's icons).
3. **Both at once**, and a setting for which signal goes out (master, tape, input).

Each step is proved first in op1emu where its USB/IP allows (endpoints there complete only at the length asked:
E128), then on the unit from RAM with the self-restarting test image (`jimos-os-miditest`'s pattern). macOS's Audio
MIDI Setup and a recording at 44.1 kHz in a DAW are the judge. Isochronous transfers are new to the driver, so
`usb.c` gains them carefully, endpoint 0 and the developer commands untouched.

## The implementation plan (2026-12-07), with high speed

USB audio and high speed ([usb-high-speed.md](usb-high-speed.md)) are planned as one sequence: the endpoint map
depends on the speed, and both need the same new piece, USB served from an interrupt.

### What the manuals settle

- **Isochronous endpoints are served on the start-of-frame interrupt** (HRM p26-33 to 26-37, "Peripheral Mode, ISO
  IN/OUT"): ISO_T or ISO_R in the endpoint's CSR, the first two packets preloaded (double-buffered), then an ISR on
  SOF (USB_INTRUSBE's SOF bit) loads each next packet and sets TXPKTRDY, or takes each received one.
- **An audio packet is "large":** 44.1 kHz, 16-bit stereo is 44 or 45 frames a millisecond, 176-180 bytes, over the
  128-byte FIFOs of endpoints 1-4. Audio goes on endpoints 5-7 (1024-byte FIFOs, Table 26-1) at either speed.
- **The USB controller's interrupts** are USB_INT0-2 (peripheral IDs 52-54: SIC_IMASK1 bits 20-22, SIC_IAR6),
  IVG10 by default; USB_GLOBINTR picks which line each source drives (p26-102). The driver today routes them all to
  INT0, unmasked nowhere, and polls.
- **Anomaly 05000483** (silicon 0.2, the unit's): a core read of one endpoint's FIFO interrupted by a read of
  another's is corrupted. Once an ISR touches a FIFO, every main-loop FIFO read (endpoint 0's setup and data, MIDI's
  endpoint 1, disk mode's endpoint 2) runs with interrupts off, and none sits in a branch's shadow (three NOPs), or
  goes through the USB DMA.
- **Priority.** The audio render (IVG11) takes up to about 1.3 ms of its 2.9 ms. The USB ISR is at IVG10 (its
  default), served first when both wait, but **not nested inside the render**: E183 tried that (the render's handler
  with RETI pushed) and the unit crashed at once, the stack pointer below the scratchpad. So a start of frame may wait
  up to a render, and each isochronous endpoint keeps **two packets queued** (the FIFO double-buffered, HRM p26-33):
  the one going out and the next, 2 ms of lead against a 1.3 ms wait. Timing comes from USB_FRAME (the frame number,
  p26-109), not from counting interrupts, which a late one would merge.

### The steps

0. **Does the unit negotiate high speed?** *Yes (E182): HS_MODE 1, the Mac sees high speed, every developer command
   works; the high-speed map holds.* One RAM run (the self-restarting test image's pattern, E128, built as
   `jimos-os-hs`): USB_POWER with HS_ENABLE as TE-BOOT sets it (0x20, then SOFT_CONN: 0x60, E30), the device
   qualifier answered, and at high speed only the vendor interface offered (MIDI's 64-byte bulk endpoint isn't legal
   there). The log says HS_MODE; the Mac's `system_profiler SPUSBDataType` says the speed; the developer commands must
   all still work. Processor-only, no chip written. Either answer decides the map: high speed (the table in
   usb-high-speed.md) or full speed (audio on 5 and 6, MIDI stays on 1).
1. **USB from an interrupt.** *Done (E183): starts of frame and resets at IVG10, 999 a second at full speed; MIDI and
   the developer commands unchanged; not nested in the render.* USB_INT0 unmasked at IVG10 for SOF and the audio endpoints only; endpoint 0, MIDI and
   disk mode stay polled in the main loop, their FIFO reads with interrupts off (05000483). The SOF ISR counts frames,
   timestamps them against the codec's frame count (both clocks seen at once), and does nothing else yet. Proved:
   MIDI, disk mode and every developer command unchanged; audio late 0; the stack's least free logged.
2. **OP-1 to computer** (UAC1, isochronous IN, asynchronous). *Done (E184): 10 minutes of a frame count recorded on
   the Mac with no frame lost or repeated; `tools/usb_audio_check.py`, `tools/macos/usb_record.swift`.* The render (IVG11) appends the master after its effects
   (what the album records) to a ring in L1; the SOF ISR sends 44 or 45 frames a packet, one more or less when the
   ring drifts from half full (the codec's crystal is the master; the computer follows the packet lengths). The
   descriptors: audio control with its header listing the streaming interfaces and MIDI's, an input terminal "OP-1",
   an output terminal "USB streaming", the streaming interface with alternate setting 0 (no bandwidth) and 1 (16-bit
   stereo, 44.1 kHz, async), the endpoint's maximum 180 bytes (FS) or the high-speed equivalent. Judged by: macOS's
   Audio MIDI Setup lists "OP-1" as an input; a DAW records a 1 kHz tone from the OP-1 without clicks for 10
   minutes (the recording checked with `tools/audio_stats.py`: no gaps, no repeats); audio late 0 on the unit.
3. **Computer to OP-1** (isochronous OUT, asynchronous with a feedback endpoint). *Done (E186): "usb in", a third
   fixed input (the owner, 2026-12-07; ADR 0012's amendment); three minutes of a frame count looped through the unit
   with none lost; the feedback 10.14 a millisecond at both speeds (the Mac ignored USB 2.0's 16.16 at high speed).* The SOF ISR takes each packet into a
   second ring; the render reads it as the input source "usb" beside mic and line. The feedback endpoint (endpoint 3
   or 4, isochronous IN, 3 bytes 10.14 at full speed, 4 bytes 16.16 at high speed) reports the codec's real rate,
   measured against SOF over a second. Judged by: the Mac plays into the OP-1 (output device "OP-1") for 10 minutes
   with the ring neither emptying nor filling; a tone in, recorded on the tape, checked for gaps.
4. **Both at once,** and the setting for what goes out (the master, the tape, the input), in the settings page.
   *Done for the master and the input (E187): settings' "usb out"; both ways at once since E186's loopback. The tape
   alone is still to do: it needs a tap after the tape in the core's audio graph.*
5. **High speed in the driver** (if step 0 says yes): *Done (E185): jimos-os at high speed, MIDI on endpoint 5 both
   ways, the audio stream unbroken; disk mode reconnects at full speed for now.* HS_ENABLE; the device qualifier and the other-speed
   configuration; packet sizes by the negotiated speed; MIDI to endpoint 5 (bulk 512), disk mode's bulk to endpoint 5
   in its own configuration; audio unchanged on 6 (one packet every 8 microframes, bInterval 4). Full speed stays the
   fallback when HS_MODE is 0, and on a USB 1.1 port.
6. **The screen stream** (endpoint 7, bulk IN, high speed only): *Done (E188, E190): 42 whole frames a second (E190: the copy driven by the start of frame, the packets by USB DMA;
   E188's first version managed 21), the display at 42 and audio never late, `tools/screen_stream.py`; live on the Mac
   with its sound: `jimos watch`. The input's near-misses while it streams (E188) open.* the display's changed 32-wide blocks as they are
   copied (E89), with the frame's time; a frame the stream can't take is dropped, never waited for.
7. **`jimos record OUT.mp4`:** *The simulator's version done (2026-12-07): `jimos record OUT.mp4 --do "CMDS"`, the
   simulator's `record` command writing 30 frames a second on its virtual clock (the screen at 2x in a plain drawing of
   the unit, keys lit while held, an encoder lit as it turns), muxed with its `--wav` by ffmpeg. From the unit done too (E189): `jimos record OUT.mp4 --target device --for SECONDS
   [--do "CMDS"]`, the screen stream, the USB sound and the keys from the log, in the same drawing; turns not shown (the
   unit doesn't log them).* the simulator's version first (no hardware: `jimos-sim`'s virtual clock, frames and
   audio exactly in step), then from the unit, live: the screen stream, the USB audio and the input events,
   timestamped against USB frames.

Steps 0 and 7's simulator version need nothing else; 1 comes before 2-6. Each step is its own experiment entry, run
on the unit from RAM, the developer commands checked every time.

## Syncing: where Ableton Link fits

Link is a network protocol (UDP multicast between peers on a LAN); the OP-1 has a network only if its USB offers one
(below). Either way JimOS makes tempo and phase sources pluggable, so a utility module brings in any of them:
- **The clock already is a module** (`JIM_MODULE_CLOCK`, ADR 0009). Since ABI 7 (ADR 0012) any module may post the
  transport's actions (`SET_TEMPO`, `SET_METER`, `START`, `STOP`, `LOCATE`): a sync source is a module that posts them
  from outside instead of from its own knob.
- **USB MIDI clock** (0xF8 ticks, start, stop, song position) arrives on endpoint 1 already. A "midi clock" clock
  module needs the host to pass it MIDI's real-time messages, a small host change: today `jim_os_midi` takes the
  3-byte kinds only. Sending clock out is the mirror.
- **Link through the computer:** a small companion program on the Mac joins the Link session and sends the OP-1 tempo
  and beat phase. Either as MIDI clock (no new device code at all), or, more precisely, as a vendor message on
  endpoint 0 ("tempo, beat at time t") that a "link" clock module reads and slews to. The phase stays within a few
  milliseconds because both sides timestamp against USB's frames.
- **A network over USB, with Link on the OP-1 itself.** Someone has done this on the stock firmware (2026-12-04,
  the owner pointed at it): Volker Junginger's SYNC 2.0.2 mod for Opus (github.com/VolkerJunginger/OP-1). Read for
  design only; it is GPL-3 (its Link port GPL-2.0-or-later, as Ableton's Link is), so none of it comes into MIT
  JimOS. How it works:
  - USB CDC-ECM (the computer sees a USB Ethernet adapter, no driver needed on macOS), bulk endpoints, beside MIDI.
  - lwIP 2.2.1 (a small TCP/IP stack), no OS, one worker; an AutoIP link-local address (169.254.x.x).
  - A C port of Link's protocol, about 2,500 lines checked byte for byte against Ableton's C++ (Link 4.1.1): UDP
    multicast discovery on 224.76.78.75:20808, the peers' clock measured by ping (the median of 101 round trips under
    50 ms, a drift estimate), the session's tempo, beat timeline and start/stop. Up to 8 peers.
  - Link Audio as well (Live's audio over Link: PCM16 in UDP, a few hundred bytes a packet), both ways.
  - Its own notes say Live interoperability and the Blackfin's performance were untested in that release.
  So Link on the unit is possible and no longer a research problem. For JimOS it is a utility module from disk (M8),
  under its own licence: a "link" module that posts the tempo and the transport's actions, over a small network service the platform
  offers (ECM framing in `usb.c`; the IP stack inside the module or the platform). Its cost: the stack's memory
  (tens of KB, SDRAM), and the main loop's work every few ms, never the audio path.

So the steps for sync: (a) MIDI real-time messages into and out of the host, (b) a "midi clock" clock module,
(c) Link: either the companion (no device network) or Link on the unit over CDC-ECM as SYNC does, as a module.
None of these needs the audio work first.
