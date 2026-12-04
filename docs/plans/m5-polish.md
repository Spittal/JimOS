# M5 polish: the owner's first pass on SOUND12 (2026-12-03)

**Status:** built 2026-12-03, all ten (the commits named in each item's test line), in the simulator; the unit's
check comes with SOUND13. Each item says what changes, where it lives (the lane that owns the file), and how it is
tested. Open questions for the owner are at the end. Order: the transport and the sound keys first (they are the
most used), then the lists, then the pages' drawing.

## 1. The sequencer key toggles

Today the sequencer key turns the note effect on and shows its page, and turns it off only when pressed **on** its
page; pressed elsewhere while on, it just shows the page. Change (os.c, `pages_key`): a click is on/off, wherever you
are. Turning on shows the sequencer's page; turning off goes back to the mode's own page. Shift + the key stays the
list. The key's LED (if it has one) follows on/off. Test: m5_pages.jss (on, play, off from the synth page, the notes
stop).

## 2. The tape's transport works everywhere

Rec, play and stop belong to the multitrack in **every mode**, not only on the tape's page (os.c: deliver
`JIM_MKEY_REC/PLAY/STOP` to the tape whatever is on screen; a page whose module also asks for them, such as the
tempo page, gets them too). The tape's own screen still needs tape mode to see. Test: a session starts the tape
from synth mode and records a note.

## 3. Recording level: a meter and a gain on the tape, and the stock's preview

- **The tape** (engines/tape, the Mix lane's): a record gain (a control on its page) and an input meter on its
  screen, like the sampler's sampling page.
- **The preview** (the stock way): on the tape's page you hear the live sound at the level it will be recorded (the
  gain applied, and what clips shows on the meter); on any other page you hear it at full level. The host tells the
  tape whether its page is shown (a `JIM_EVENT_KEY` of `JIM_MKEY_MODE` up and down is taken; proposal: the tape asks
  for nothing new: the host passes "shown" as a parameter the tape declares, hidden from the screen). Decided with
  the Mix lane's plan, then tested in tape_features.jss.

## 4. The click follows the tape

The metronome clicks only while the multitrack plays (stock 10.3: "play starts it"). The host already gives the
clock module play and stop on its page; with item 2 the transport keys reach both the tape and the clock module,
so the click starts and stops with the tape. The tempo page's own play/stop goes away (help updated). Later, with a
transport in `jim_clock.running` written by the tape (an ABI 7 question), the tape's end and its loop drive it too.

## 5. The sound keys always choose a sound

1-8 choose that sound of the channel whose page was shown last (synth or drum), from **any** mode: the tape's, the
mixer's, a page over a mode (tempo, album, a modulator). The exception stays: a module on screen that asks for the
number keys (the tape) gets them. Today they work only in synth and drum mode, on the main page or T2. os.c; a
session presses 3 from mixer mode and finds sound 3 in synth.

## 6. Modulators stack, like effects

- **T4** shows the modulator last shown; **shift + T4** the list, exactly the effects list's way: a row per
  modulator in order, "add new modulator", orange scrolls, an orange click opens, shift + orange click deletes,
  shift + orange turn moves; blue, green and white turn the row's **listed** controls (ABI 5 `listed`).
- The host already keeps four modulator places per unit (JIM_MODS_MAX) and routes each; this is the shell's list
  (os.c: the effects list's code made to serve both chains) and each modulator's own target.
- **The LFO lists rate and depth** (engines/lfo: `listed = { rate, depth, 0 }`, the Effects lane's file).
- Test: two LFOs on one synth, each on its own target, from the list; the list's bars move rate and depth.

## 7. The sound browser scrolls with blue and green

The owner prefers the stock's: **blue scrolls the engines, green scrolls the presets**; each preset plays as it is
highlighted, as now; an orange click keeps it, a blue click leaves (core/os/src/browser.c, the Presets lane's
file). The scroll-style setting is then about the other lists only (still the owner's to-do). presets*.jss
updated.

**Reverted (the owner, 2026-12-03): "remove blue green scrolling on browser lists".** Orange scrolls the column the
cursor is in, as every list; an orange click enters the presets or keeps one, a blue click goes back. Blue and green
turn nothing in the browser.

## 8. Octave keys

See question 2: left and right already move the keyboard an octave in synth and drum mode, except where a module on
screen takes them (endless's page, the tape). Likely fix, pending the answer: shift + left/right stay bend, and the
octave is shown (the bar, or the keys' LEDs if they have them), and the arrows reach the octave on every page that
doesn't use them.

## 9. Endless shows where you are editing

A blue bar under the step being edited on endless's page (engines/endless, the Time lane's), in the encoders'
colour, moving as notes are entered and as left and right step. time screens test (test_time_screens) and a golden.

## 10. The samplers: a check on drum mode, and waveform previews

- **Check:** the drum sampler in drum mode, in the simulator (a session like sampler_record.jss: sample, then each
  of the 24 keys plays its part) and on the unit (record from the mic, play the kit).
- **Previews:** a waveform of the highlighted sample wherever samples are chosen: the library's list (input page)
  and the sound browser's presets when a sampler's sound names a sample. The library module draws its own (it reads
  the sample in idle()); the browser needs the peaks from the core (a small API in store.c: a sample's peaks at a
  given width, read in the main loop and cached).

## The owner's answers (2026-12-03)

1. **The sequencer key turned on** goes to its page, as stock; its page shows when it is **off**.
2. **Octave:** as stock, the octave as a number in the middle of the screen when the arrows change it.
3. **The record meter** shows the level after the gain.
4. **Waveform previews** in the modules that use samples (the samplers, the library).

And in general: UI and UX decisions follow the stock firmware and its manual (roadmap.md, Decisions).

## The owner's second pass (2026-12-03, on SOUND12)

- **The sequencer key is the channel's sequencer feature on or off** (synth and drum each their own, as stock),
  whichever sequencer is chosen; off, its page is an empty state ("sequencer off"). With none chosen, the first
  click turns on the first (endless). Shift + the key: the list. Built.
- **Modulators: eight a unit,** as effects (JIM_MODS_MAX 8). Built.
- **The multitrack chooser: built,** shift + T1 on the tape's page, as shift + T1 chooses the engine in synth and
  drum (the shell keeps shift + T1 there though the tape takes the T keys). Shift + tape stays the stock's erase.
