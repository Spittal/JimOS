// The kinds of module as the directory shows them: in the order a musician meets them, each with its heading, a line
// about it and the encoder colour its block is drawn in when it has no screen.
export interface KindView { kind: string; plural: string; what: string; colour: string }

export const KINDS: KindView[] = [
  { kind: "synth", plural: "SYNTHS", what: "Instruments for the synth channel.", colour: "var(--orange)" },
  { kind: "drum", plural: "DRUMS", what: "Instruments for the drum channel: the keyboard's keys are its sounds.", colour: "var(--orange)" },
  { kind: "effect", plural: "EFFECTS", what: "In a channel's rack or the master's: they change the sound.", colour: "var(--green)" },
  { kind: "note", plural: "NOTE EFFECTS", what: "Sequencers and note tools: notes in, notes out.", colour: "var(--blue)" },
  { kind: "modulator", plural: "MODULATORS", what: "They move another module's parameter.", colour: "var(--blue)" },
  { kind: "synth-expression", plural: "SYNTH EXPRESSION", what: "How the synth channel plays: voices, glide, velocity, tuning.", colour: "var(--white)" },
  { kind: "drum-expression", plural: "DRUM EXPRESSION", what: "How the drum channel plays each hit.", colour: "var(--white)" },
  { kind: "input", plural: "INPUTS", what: "The input channel's sound: the mic, the line in, USB, the radio, samples.", colour: "var(--green)" },
  { kind: "tape", plural: "TAPES", what: "The multitrack.", colour: "var(--white)" },
  { kind: "mixer", plural: "MIXERS", what: "The tracks and the live sound into the master.", colour: "var(--white)" },
  { kind: "recorder", plural: "RECORDERS", what: "The album: the master, recorded.", colour: "var(--white)" },
  { kind: "clock", plural: "CLOCKS", what: "The tempo's page and the click.", colour: "var(--blue)" },
  { kind: "utility", plural: "UTILITIES", what: "Pages about the unit itself.", colour: "var(--white)" },
  { kind: "master", plural: "MASTER", what: "The master's own page and stage.", colour: "var(--white)" },
];

export const kindOf = (kind: string) => KINDS.find((k) => k.kind === kind) ?? { kind, plural: kind.toUpperCase(), what: "", colour: "var(--white)" };

/** Bytes as the unit's pages say them. */
export const size = (bytes: number) => (bytes < 1024 ? `${bytes} B` : `${(bytes / 1024).toFixed(bytes < 10240 ? 1 : 0)} KB`);
