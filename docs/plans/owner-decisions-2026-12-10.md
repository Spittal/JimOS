# The owner's decisions, 2026-12-10

**Status:** decided, to build after the running lanes (store2, polish2) merge. Each line quotes or restates the
owner.

1. **Module limits.** The owner: "are there strict limits in place for what modules can use? I think just allow
   anything ... limiting right now feels premature." So: no per-callback stack budgets for an isolated module; its
   only stack limit is its own stack (a fault there stops the module, as any fault does), made as large as memory
   comfortably allows. A privileged module runs on the core's stack, so its budget stays: overflowing it would
   corrupt the core, not stop the module. What stays for everyone because it is physical or protects the audio:
   the memory that exists, and the audio deadline (a module that would make audio late is stopped). The tape's
   `background()` 256 bytes is approved with this.
2. **Keys at velocity 127** (2.1 dB louder than at 100): kept.
3. **Isolation:** "if it can be isolated, it should be isolated." The tape, mixer, recorder and library ship
   isolated.
4. **The master secondary is renamed "master"** (type `master`), and sits **before** the master's effects rack:
   mixer → master (T2) → the master's effects (T3) → out. **The click never reaches the recorder:** it joins after
   the recorder (or goes to headphones only, per the clock's setting), never on a path the album records.
5. **The master place** costs nothing and is skipped when empty, and gets the same overload protection (bypass) as
   effects.
6. **Presets hold the play style.** "Each synth engine should load a preset and these settings should live in a
   preset. If I hit shift + T1 to change engine it just swaps engine and nothing else. If I hit shift + 1 or
   shift + 2 etc. that loads a preset which will snap it back to whatever the preset's setting is." So: a sound
   (preset) carries its play-style module and that module's settings and curve; shift + T1 lists engines and
   swaps only the engine, keeping the play style, effects and modulators; shift + 1-8 loads a preset whole. The
   play-style settings are no longer a separate shared set between play styles: they belong to the sound.
7. **A shift + tempo list** chooses the clock module, like every other place.
8. **Release 0.1.5** waits for the running lanes.
