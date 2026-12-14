# M5: Pretty much stock parity

**Status:** approved by the owner, 2026-12-02. **Built, 2026-12-03:** every lane's modules are merged and the
host's half of ADR 0009 is wired in core/os and on both platforms ("The host as built" in the ADR); E110 ran it all
on the unit from RAM. Left: the scroll-style setting (the owner's to revisit), NAND storage (its experiment and
safety review), the sine's factory envelopes (a preset can't carry a voice bank yet), more than one modulator a
unit on screen (the host keeps four), and the stock's sides A and B (the owner chose one recording).

The goal: what an OP-1 owner expects day to day, done the JimOS way. Not every
stock engine, effect or sequencer: a few of each, and the services behind them
(presets, sampling, tempo, the mixer, album). The OP-1 guide v2.2 is the
reference for behaviour (`local/datasheets/adi/op-1-manual-v2-2-479248.pdf`;
its text copy in `local/datasheets/text/op-1-manual-v2-2.txt` loses most pages'
graphics, so read the PDF's pages too).

## Lanes (docs/parallel.md)

| Lane | Owns | Builds |
|---|---|---|
| Platform | core/, platform/, the module contract | over-budget bypass; the contract additions below, then the freeze; storage (simulator first, NAND after its safety review); mixer and modulation plumbing (signal-flow.md stages 2-3); review and merge |
| Sampler | `modules/sampler`, `modules/drumsampler` | record from the mic or line in; trim, pitch, loop; a drum kit of 24 slices from one recording |
| Voice | shared voice code in `core/dsp` (envelope, voice allocation), its use in sub and sine | an envelope (ADSR) and a play mode (poly, mono, legato, portamento, unison) every synth engine gets |
| Presets | the preset format, the browser | the sound browser, save and recall, drum kits |
| Time | the metronome, `modules/endless`, `modules/arp` | BPM, tap tempo, the metronome's click; the endless sequencer and an arpeggiator |
| Mix | the mixer module, the album recorder | the mixer page (each track's level, pan, EQ); album: the master bounced to side A or B |
| Effects and LFO | `modules/delay`, `modules/reverb`, `modules/lfo` | a delay and a reverb; one LFO once modulation exists |

Module lanes work in the simulator only, each in its own worktree
(`./jimos worktree`); the Platform lane holds the unit, does device checks,
reviews and merges.

## Order

1. Each module lane writes its plan (`docs/further-reading/plans/m5-<lane>.md`): what it
   builds, from which guide pages, and what it needs from the core or the
   module contract.
2. The Platform lane folds those needs into the contract (state save and load
   for presets, tempo and transport, recording into a module's memory,
   modulation targets) and freezes it.
3. The lanes build against the frozen contract.

## The owner's decisions (2026-12-02)

- **The preset browser:** two columns, the engine then its presets, like the
  stock browser, but navigated the JimOS way: orange scrolls the first column,
  an orange click enters the second, orange scrolls there, and a blue click
  goes back.
- **To do, settings: a scroll style.** "JimOS" (orange scrolls every list, the
  default) or "stock" (blue and green, as the OP-1 does), for the owner to
  revisit.
- **Two sequencers:** endless and an arpeggiator.
- **Storage on the NAND is planned properly:** an experiment, the safety
  review (SAFETY.md S3), and the owner's approval before anything writes it.
  Until then, presets and samples persist in the simulator (files on the host)
  and on the unit only until restart.
- Nothing else for now (no FM radio, no further effects).
