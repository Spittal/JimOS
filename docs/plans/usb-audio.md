# USB audio, and syncing to other gear (M7)

**Status:** planned 2026-12-03. The owner: "USB audio... keep in mind things like Ableton Link and stuff should be
considered, not necessarily supported but can be added with a utility module".

## What the OP-1 has

- **USB:** the BF524's own controller (a Mentor USB OTG core), full speed (12 Mbit/s) as JimOS runs it.
  - Endpoint 0 serves the developer commands; endpoint 1 serves MIDI (E128).
  - Endpoints 5-7 have 1024-byte FIFOs (HRM Table 26-1), the ones for isochronous audio.
- **Audio:** 44.1 kHz from the codec's own crystal (16.9344 MHz, E44), so not locked to USB's 1 kHz frames. The two
  clocks drift apart by a few parts per million; whichever side follows has to adapt.
- **The stock firmware** is a composite device: "OP-1 Midi", audio in and out, "OP-1 Disk".

## USB audio: the steps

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

## Syncing: where Ableton Link fits

Link is a network protocol (UDP multicast between peers on a LAN), and the OP-1 has no network. So Link can't be
spoken by the OP-1 itself. What JimOS can do is make tempo and phase sources pluggable, so a utility module brings in
any of them:
- **The clock already is a module** (`JIM_MODULE_CLOCK`, ADR 0009: `clock_out` sets the tempo, the bar, running).
  A sync source is a clock module that sets `clock_out` from outside instead of from its own knob.
- **USB MIDI clock** (0xF8 ticks, start, stop, song position) arrives on endpoint 1 already. A "midi clock" clock
  module needs the host to pass it MIDI's real-time messages, a small host change: today `jim_os_midi` takes the
  3-byte kinds only. Sending clock out is the mirror.
- **Link through the computer:** a small companion program on the Mac joins the Link session and sends the OP-1 tempo
  and beat phase. Either as MIDI clock (no new device code at all), or, more precisely, as a vendor message on
  endpoint 0 ("tempo, beat at time t") that a "link" clock module reads and slews to. The phase stays within a few
  milliseconds because both sides timestamp against USB's frames.
- **A network over USB** (CDC-NCM, so the OP-1 has an IP link to the computer) would let a Link peer run on the OP-1
  itself. It's possible, but a TCP/IP stack and Link's protocol on a 400 MHz Blackfin is a large project for little
  over the companion. Not planned.

So the steps for sync: (a) MIDI real-time messages into and out of the host, (b) a "midi clock" clock module,
(c) the Link companion and its clock module, when wanted. None of these needs the audio work first.
