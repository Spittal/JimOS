// The kinds of module as the directory shows them: in the order a musician meets them, each with its heading and
// the encoder colour its block is drawn in when it has no screen.
export interface KindView { kind: string; plural: string; colour: string }

export const KINDS: KindView[] = [
  { kind: "synth", plural: "SYNTHS", colour: "var(--orange)" },
  { kind: "drum", plural: "DRUMS", colour: "var(--orange)" },
  { kind: "effect", plural: "EFFECTS", colour: "var(--green)" },
  { kind: "note", plural: "NOTE EFFECTS", colour: "var(--blue)" },
  { kind: "modulator", plural: "MODULATORS", colour: "var(--blue)" },
  { kind: "synth-expression", plural: "SYNTH EXPRESSION", colour: "var(--white)" },
  { kind: "drum-expression", plural: "DRUM EXPRESSION", colour: "var(--white)" },
  { kind: "input", plural: "INPUTS", colour: "var(--green)" },
  { kind: "multitrack", plural: "MULTITRACKS", colour: "var(--white)" },
  { kind: "mixer", plural: "MIXERS", colour: "var(--white)" },
  { kind: "recorder", plural: "RECORDERS", colour: "var(--white)" },
  { kind: "clock", plural: "CLOCKS", colour: "var(--blue)" },
  { kind: "utility", plural: "UTILITIES", colour: "var(--white)" },
  { kind: "master", plural: "MASTER", colour: "var(--white)" },
];

export const kindOf = (kind: string) => KINDS.find((k) => k.kind === kind) ?? { kind, plural: kind.toUpperCase(), colour: "var(--white)" };

/** Bytes as the unit's pages say them. */
export const size = (bytes: number) => (bytes < 1024 ? `${bytes} B` : `${(bytes / 1024).toFixed(bytes < 10240 ? 1 : 0)} KB`);
