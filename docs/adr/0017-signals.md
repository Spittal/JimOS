# ADR 0017: Signals: what the OS shows follows what changed

**Status:** accepted 2026-12-08 (the owner: "the input selector should be part of core and then the list views
should just be reading that state and be watching for changes ... I want it to work for other parts of the app, for
example if there's a settings screen that's speaker on or headphones on ... I kind of want it to be core to this OS").
Internal to the core: no module ABI change.

## Context

The jacks (E198) gave the OS facts that change by themselves: a cable goes into the input jack and the input should
become the line in, whatever page is showing. The first version decided that in the shell and then redrew the inputs
list by hand, a page-specific patch. Around it were three more hand-rolled versions of the same idea:
- a snapshot of the shared state (tempo, rate, transport, input) compared each pass, redrawing on a difference
  (ADR 0012's "a view follows its store");
- the battery and charging, kept "as drawn" and compared each second;
- the load meter, compared by how it looks.

ADR 0012 gives one state the whole system shares, changed by asking. It doesn't say how the screen, or anything
else, learns that a fact changed, and facts that aren't the modules' business (a jack, the speaker, the battery)
have no place in it.

## Decision

1. **Signals** (`core/os/src/signal.h`): named int32 values the core owns, one revision counter for all of them. A
   signal is fed by whoever knows it: the shell copies the shared state's fields each pass (ADR 0012 stays the truth
   for those), the platform's facts arrive through the HAL (`jim_hal_jacks`, the battery), and the OS's own values (the
   load meter as it looks, the speaker) are set where they are decided. Feeding the same value is nothing; a new
   value bumps the revision.
2. **Views read; the shell redraws when the revision moves.** No view subscribes. A page reads the signals (or the
   state) as it draws, and the shell draws again whenever the revision has changed since its last frame. Whoever
   changed a fact (a key, a cable, MIDI, a module's action) its views follow at the next frame, and no sender knows
   which page is showing.
3. **Effects** are what a change does beyond the screen: a function registered at start against a signal, run when
   it changes, with the new and old values. They are the only place a fact's consequences live:
   - the jacks' input effect: a cable in makes the line in the input if the mic was; out, back to the mic if the line
     in still was (a computer's sound or an input module stays);
   - the jacks' output effect: the speaker signal off while a cable is in the output jack;
   - the speaker's effect: `jim_hal_speaker(on)`. The platform only switches the amplifier; the core decides. A
     setting ("speaker: auto, off") is another input to the same signal.
   An effect may post actions and feed other signals, never its own.
4. **Main loop only.** The audio path never touches signals: it publishes the shared state, and the shell feeds the
   signals from it.
5. **The cursor is the user's.** A list's highlighted row is the view's own state: when the fact it marks changes
   ("in use"), the mark moves and the cursor stays.

## Consequences

- One mechanism for "what's on screen is stale": the state snapshot, the battery's and the load meter's compares are
  gone. A new fact to show (a jack on a settings page, the speaker's state) is a signal fed where it is known and read
  where it is drawn.
- Modules still read `jim_state` (ADR 0012); signals are the core's, not part of the ABI. A module that should see a
  signal (say, the jacks) asks for it as an ABI amendment, with the owner. (Since ADR 0020: a module reads services'
  states, each service's settings are signals, and a new fact for modules is a service's field, not an amendment.)
- Effects run synchronously inside `jim_signal_set`, so their order is the registration order, and a loop (two
  effects feeding each other) would recurse; the rule in 3 forbids an effect feeding its own signal, and the set
  registered at start is small enough to read.
- The jacks are fed only once the setup is restored (`jim_live_restored`), so a cable in at start wins over the mic
  the setup kept; the speaker therefore follows the output jack from then on (about a second after start).
