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
