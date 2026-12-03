# ADR 0008: The slot graph: channels, chains, the master, live changes

**Status:** accepted, 2026-12-02. It implements docs/plans/signal-flow.md, the
owner's direction, in stages:
- **Stage 1** (this ADR, E99): channels, insert chains, the master chain, the
  recorder's place, CPU meters.
- **Stage 2:** the mixer slot.
- **Stage 3:** note effects and modulators.
- **Stage 4:** the clock slot.

Each later stage amends this ADR.

## Context

Until now the host was a fixed chain of three slots: synth, then drum, then
input (when monitored), then the tape, then out. The signal flow asks for:
- channels whose effect chains are of any length, "unlimited within CPU";
- a master with its own chain;
- a recorder stage;
- slots added and removed while sound plays.

Doing that needs answers to four questions:
- how a slot is addressed;
- where its state lives;
- how the audio path sees a change safely;
- how CPU is accounted for.

## Decision

**Units and places.**
- **The units:**
  - three channels: synth, drum and input;
  - the tape;
  - the master;
  - the recorder.
- **A slot** is a unit plus a place in it. In a channel, place 0 is its
  source and places 1..n are its inserts, in order. In the master, places
  1..n are its effects.
- **The old `jim_slot` values remain** as names for the synth, drum and
  input sources and the tape, so existing platforms and modules keep working.
- **Chain length:** at most `JIM_CHAIN_MAX` (8) inserts per channel and 8
  effects on the master. A fixed cap keeps the audio path's tables static.
  The real limit is the CPU (below); 8 is a ceiling nobody should reach on
  this processor.

**The order, each audio chunk (64 frames).**
1. Each active channel: its source, then its inserts, in place.
   - The synth's and drum's sources ignore their input.
   - The input channel's source gets the platform's input (`process`'s input:
     an input-kind module reads it). It is active while the mic key has the
     input on, as before.
2. The channels summed with saturation: what is heard live.
3. The tape: it hears that and adds its own playback, as before. *(Stage 2
   puts the mixer slot between the tape and the master.)*
4. The master's effects, in place.
5. The recorder slot, when there is one, reads the result *(no recorder
   module yet)*.

Chunks of 64 frames bound the working buffers at two stereo pairs: 1 KB of
L1. Every module is already block-size invariant, so the chunking changes no
sound.

**Memory.** The platform gives the core an arena:
- **fast memory** (L1 data, small);
- **slow memory** (SDRAM, large).

A module added at run time gets its state from fast memory if it fits there,
otherwise slow. Its `bulk_size`, if any, comes from slow memory, zeroed. The
arena is only ever touched from the main loop: first-fit, freed blocks merged
with their neighbours. Sources the platform sets itself (`jim_os_set_module`)
keep the memory the platform gave them.

**Live changes.**
- **The main loop prepares an addition:** it allocates the state, calls
  `init`, sends the initial values of the named parameters (endless ones
  skipped, as E98 found), then queues an *insert* command.
- **The audio path applies it** between blocks, in queue order with the
  events, so no block sees a half-changed chain.
- **Removal** is a *remove* command. The main loop frees the state only once
  the audio path has passed that command (`jim_audio_reached`, E90's marks).
- **The audio path never allocates** and never waits.

**CPU.**
- **Measured, not estimated:** the platform supplies a cycle counter
  (`jim_hal_cycles`, and its rate). The audio path adds up each slot's cycles
  over every 1 s window, and the core turns them into per mille of the
  window's audio time.
- **Reported:** each slot's figure is shown on its page and logged on the
  unit.
- **Over budget:** an effect that pushes the measured total past the budget
  (`JIM_CPU_BUDGET`, 850 ‰: what late 0 needs, per system-budget.md's
  headroom) is bypassed after its first measured window, with a message.
  That is "unlimited within CPU": the CPU says no, not a count. *(Bypassing
  follows once the meters are measured on the unit.)*

**The UI (synth, drum and master modes)** (the owner's design, E100; it
replaces stage 1's first version, which stepped through effects with T3).
- **T1** shows the source. **T3** shows the effect last shown, or the first.
  With none, the page is an empty state: "no effects", and shift + 3 "effects
  list" above key 3. Nothing is added from there; only from the list (the
  owner, E104).
- **Shift + T3** opens the **effects list**: a row per effect in the chain's
  order, then "add new effect". Each effect's row has a small bar for each
  control it lists (ABI 5, `listed`), in the colour of the encoder that turns
  it, and the arrow: an orange click opens it.
  - **Orange** scrolls the rows, as every list (E104). **Shift + orange**
    moves the highlighted effect earlier or later; never the "add" row.
  - **Blue, green and white** turn the highlighted effect's listed
    controls. The drive and the EQ list only their mix, on white.
  - **An orange click** on an effect opens its page. On "add new effect" it
    opens the effects to add, where orange scrolls, an orange click adds the effect
    at the end and opens its page, and a blue click goes back.
  - **Help, held,** explains the row the cursor is on, titled with where it
    is ("effects / drive"), in icons, left to right by encoder: blue turn
    scrolls the list, shift + blue turn moves it, each listed control, the
    orange click opens it, shift + orange click deletes it.
  - **Shift + orange click** asks to delete the effect, in a pop-up like the
    crash page: an orange click deletes, any other key keeps it.
- **Lift does nothing here:** the list is the one way to delete.
- **The master mode** works the same way, without a source.

**Not prescriptive about tracks** (the owner, 2026-12-02). The multitrack
module declares its track count; stage 2's mixer takes whatever it declares.
The host never assumes the tape's 8. `JIM_CHAIN_MAX` caps only the effects
in a chain: a fixed table size for the audio path, not a design limit.

## Consequences

- **No ABI change for modules in stage 1:** effects are `JIM_MODULE_EFFECT`
  modules as they are (drive E94, EQ E96, E97). The host API grows:
  - `jim_os_memory`, `jim_os_catalogue_add`;
  - insert and remove, by unit and place;
  - `jim_os_cpu`;
  - `jim_hal_cycles`.
- **Platforms register effects** and give the arena. The unit places the
  EQ's coefficient tables, and the FFT's, in SDRAM: they're read only when a
  band moves, and L1 data is nearly full (E97).
- **Saving:** a channel's chain belongs to its sound, and saving it waits for
  storage.
- **Undo:** none. A removed effect is gone; lift and drop as cut and paste can
  come later.

## Amendment: the guard (stage 1's over-budget bypass, 2026-12-02, E105)

Audio comes first. The audio path times each block; more than 90% of its real time, four blocks in a row, is an
overload. The main loop then **bypasses the newest effect still running**: its `process` isn't called and the sound
passes through, so the audio goes on instead of breaking up. The bottom bar says "over budget: NAME off" for 4 s; the
effect's row on the list reads "bypassed", its page's path too. While the audio already takes over 800 per mille of
its time, **no effect is added** ("can't add NAME"). **A removal gives every bypassed effect another go**; if that is
still too much, the guard bypasses again, newest first. Sources and the tape are never bypassed.
