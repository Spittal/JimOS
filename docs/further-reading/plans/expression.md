# The general expression

**Status:** built, 2026-12-09 (E292 to E296; MPE, decision 4, E314: "What MPE needs", below). The curve and the
shared code are E292, the settings E293, the keys at 127 E294, the page E295, the author's documentation
(docs/modules.md, "The envelope's curve") and the example of a second expression (`modules/swell`, removed 2026-12-12) E296. Each entry
has its numbers. Renamed from "play style" by the owner's decision of 2026-12-10 (E334): the types `synth-expression`
and `drum-expression`, the capability and service `expression`; the MPE names (per-note expression) stay.

## The idea

The expression is the core's state for a channel, read by its instrument and changed by an expression module through
the service's requests, as the transport is (the owner: "literally exactly like clock works"). The per-note work
stays the shared code inside the instrument: no call per note, the audio path as cheap as today.

## Decided

1. **The envelope is a curve the module supplies**, not four fixed settings. The owner: "maybe we don't even have the
   A D S R ideas. It just feeds in your math formula and the module creates that formula in any way it wants. In our
   case, we want it to be ADSR." The core holds a general shape (level over time while the key is held, a point where
   it waits for the release, level over time after it); an expression module makes it from any maths it likes, off the
   audio path, when a setting changes; the shared code plays it back. JimOS's own expression module offers attack,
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
   sense none. A MIDI keyboard keeps its dynamics, because velocity sensitivity is on by default; an expression may
   switch it off or reshape it.
4. **Per-note expression (MPE)**: each note its own bend and pressure. Built (E314), after the `midi` service
   (E313); the unit's keys can't send it.
5. **Chord modes are not an expression.** One key becoming several notes happens before the instrument: the note
   modules and sequencers (endless today; the owner plans chord and key modes there).
6. **Everything is documented for an expression module's author**: every setting, its range and its default ("so a
   module of the playstyle type knows how to mess around with it appropriately").
7. **Presets hold the expression** (the owner, 2026-12-10: "Each synth engine should load a preset and these
   settings should live in a preset. If I hit shift + T1 to change engine it just swaps engine and nothing else.";
   built, E335). A sound carries its expression module (by id), that module's settings and its curve: shift + 1-8
   loads it whole, a factory preset with the settings at their start. Shift + T1 lists the engines and swaps the
   engine alone. The settings are the sound's: choosing another expression module (shift + T2) keeps them, read its
   way, until another sound is loaded.

## Notes are JimOS's own events, MIDI's numbers

Asked and settled the same day: a note inside JimOS stays its own event (the note, the velocity, the exact frame),
not a MIDI message. Its numbers are MIDI's (note 0-127, velocity 0-127), so a MIDI keyboard's notes are copied
across with nothing lost, once, at the USB edge. The event can then carry what a MIDI message can't (the frame; a
note's own bend and pressure). The `midi` service documents that mapping as a promise.

## Order

After the `types` lane is merged. Then: the curve and the shared code (bench before and after, simulator and unit;
each audio golden that changes explained), the settings above, the default expression module's page, the docs. MPE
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
5. **The expression.** Settings 16 (the notes' bend range) and 17 (what pressure does: off, level) at the end of the
   row, whose maximum is now 20. A sound keeps them with the rest of the row (VOIC, core/os/src/sound.h).
6. Mono, legato and unison: the note that sounds has every voice, and its expression goes to all of them.

Left:

- ~~The expression page doesn't show settings 16 and 17~~: a fourth page, expression, shows and sets them (E325).
- ~~Only `sine` plays expression~~: every instrument on the shared voices does (E326: belt, bricks, collage,
  fabric, gears, hottub, the sampler, sink, toad), the synth's fast share grown to 1792 bytes for the block.
- Timbre is heard by gears and hottub, as their filter's cutoff (E326); the others keep it unused.
- An upper zone's notes play as plain ones. A note effect (a sequencer, the arpeggiator) between the keyboard and
  the instrument passes on what it makes: its notes carry no id unless it keeps the event's `value`. Endless keeps
  it on the keys it passes through while recording, and the arpeggiator passes none through (E327).
- On the unit, with an MPE controller: not tried (docs/further-reading/experiments, E314's checks).

The unit's own keys can't send any of it: it is for a MIDI keyboard.

## The bend glide (E352)

The owner, 2026-12-10: "Pitch bend should be customizable almost exactly like LFO speed, but not Hz: ms or sync with
beat amounts." Built as setting 18, the bend glide: how long a bend (the channel's, and a note's own) takes to
arrive, a time constant. Free, 0 (at once) or 1 ms to 2 s; synced, 1/32, 1/16, 1/8, 1/4, 1/2 note or a bar of the
tempo. The default is the bend as it always was (1/16 of the distance a tick, 11.2 ms). The page's per-note row sets
it on white, white's click between free and synced as the LFO's green click is. The tempo comes with the expression's
state (the clock's, published beside the row while the setting is synced), so no instrument needs the clock.
