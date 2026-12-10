# The general play style

**Status:** built, 2026-12-09 (E292 to E296; MPE, decision 4, E314: "What MPE needs", below). The curve and the
shared code are E292, the settings E293, the keys at 127 E294, the page E295, the author's documentation
(docs/modules.md, "The envelope's curve") and the example of a second play style (`modules/swell`) E296. Each entry
has its numbers.

## The idea

The play style is the core's state for a channel, read by its instrument and changed by a play-style module through
the service's requests, as the transport is (the owner: "literally exactly like clock works"). The per-note work
stays the shared code inside the instrument: no call per note, the audio path as cheap as today.

## Decided

1. **The envelope is a curve the module supplies**, not four fixed settings. The owner: "maybe we don't even have the
   A D S R ideas. It just feeds in your math formula and the module creates that formula in any way it wants. In our
   case, we want it to be ADSR." The core holds a general shape (level over time while the key is held, a point where
   it waits for the release, level over time after it); a play-style module makes it from any maths it likes, off the
   audio path, when a setting changes; the shared code plays it back. JimOS's own play-style module offers attack,
   decay, sustain and release and makes the curve from them.
   - The limit, accepted: the module describes the shape beforehand and isn't asked about each note. A shape that
     differs at random each note, or depends on how many keys are down, needs a rule the core applies.
2. **Built into the shared code, set through the service** (defaults the owner gave):

   | Setting | Default |
   |---|---|
   | Mono's note priority: last, lowest, highest | last |
   | Glide: always or only legato; a fixed time or a constant rate | off (zero) |
   | Tuning: a table for the channel | twelve-tone equal temperament, A = 440 Hz |
   | Velocity: how it shapes level and the curve | on: a note plays at the velocity it arrives with |
   | Key tracking: the curve stretched or scaled by the note | none |
   | Voice count | eight |

3. **The unit's own keys send full velocity, 127** (today 100), to the instrument and out over USB MIDI: the keys
   sense none. A MIDI keyboard keeps its dynamics, because velocity sensitivity is on by default; a play style may
   switch it off or reshape it.
4. **Per-note expression (MPE)**: each note its own bend and pressure. Built (E314), after the `midi` service
   (E313); the unit's keys can't send it.
5. **Chord modes are not a play style.** One key becoming several notes happens before the instrument: the note
   modules and sequencers (endless today; the owner plans chord and key modes there).
6. **Everything is documented for a play-style module's author**: every setting, its range and its default ("so a
   module of the playstyle type knows how to mess around with it appropriately").

## Notes are JimOS's own events, MIDI's numbers

Asked and settled the same day: a note inside JimOS stays its own event (the note, the velocity, the exact frame),
not a MIDI message. Its numbers are MIDI's (note 0-127, velocity 0-127), so a MIDI keyboard's notes are copied
across with nothing lost, once, at the USB edge. The event can then carry what a MIDI message can't (the frame; a
note's own bend and pressure). The `midi` service documents that mapping as a promise.

## Order

After the `types` lane is merged. Then: the curve and the shared code (bench before and after, simulator and unit;
each audio golden that changes explained), the settings above, the default play-style module's page, the docs. MPE
with `midi`.

## What MPE needs

Built, E314 (the `midi` service it stands on: E313). What each point became:

1. **The event.** A note carries an id in its event's `value` (`JIM_NOTE_ID`; 0: none, as every note until now), and
   a new event, `JIM_EVENT_EXPRESSION`, carries one note's bend, pressure or timbre (controller 74), naming the note
   by its id, or by its number, or every note. `jim_event` itself is what it was.
2. **The voice.** Each note's bend, pressure and timbre are kept beside the voices, in a `jim_voices_expression`
   block the instrument has in its state only if it plays expression (112 bytes: the instruments' states are near
   the synth's fast share, Gears 12 bytes from it). The bend is added to the voice's pitch offset and the pressure is
   in the voice's `velocity`, so the voice's tick is the code it was: 81 cycles steady (80 before; a simulator
   estimate), and a plain note on costs what it did.
3. **Which voice.** By the id the note on gave; two notes of one number with different ids are two notes.
4. **The `midi` service** maps an MPE lower zone's member channels to ids at the USB edge
   (`core/os/src/mpe.c`), with the zone's bend range (48 semitones, or what the controller sets).
5. **The play style.** Settings 16 (the notes' bend range) and 17 (what pressure does: off, level) at the end of the
   row, whose maximum is now 20. A sound keeps them in a chunk of their own (VOI3), which an older JimOS skips.
6. Mono, legato and unison: the note that sounds has every voice, and its expression goes to all of them.

Left:

- The play-style page (modules/playstyle) doesn't show settings 16 and 17 yet: they are at their defaults (48
  semitones, pressure to the level) unless a controller sets the range or a module asks.
- `sine` is the instrument that plays expression. The others take an MPE controller's notes as plain ones: each
  needs the block (its state's size permitting) and the three lines in docs/modules.md, "Per-note expression".
  Gears has 12 bytes of its fast share left, so its block needs the share grown or its state shrunk.
- Timbre is kept for the instrument to read; no instrument uses it yet.
- An upper zone's notes play as plain ones. A note effect (a sequencer, the arpeggiator) between the keyboard and
  the instrument passes on what it makes: its notes carry no id unless it keeps the event's `value`.
- On the unit, with an MPE controller: not tried (docs/experiments, E314's checks).

The unit's own keys can't send any of it: it is for a MIDI keyboard.
