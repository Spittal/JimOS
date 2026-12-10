# The general play style

**Status:** plan, 2026-12-09, the owner's decisions. Not built. It follows the play-style service (ADR 0020; the
`types` lane, E279 on), which moves today's eight voice settings behind a service unchanged. This step changes the
shared voice code (`core/dsp`, `jim/dsp/voice.h`), so every synth's sound is re-checked and the cost measured on
the unit.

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
4. **Per-note expression (MPE)**: each note its own bend and pressure. After the `midi` service; the unit's keys
   can't send it.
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
