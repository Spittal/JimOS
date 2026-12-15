// The front page's carousel (the owner, 2026-12-14): modules swap in one after another on one stage, each drawn as
// the module draws itself on the unit, while the tape beside them records a track for each instrument. A scene is
// one module's picture as a function of time: Splash.vue calls `render` every frame with what is being
// played, and puts the SVG it returns on the stage. The same call, at time 0, is the page's markup before any script.
//
// Every scene draws into the unit's art: 320 x 136 pixels (the screen above the bottom bar). Pictures the module
// draws isometric use the unit's projection (src/art/jim.ts); pictures the module draws flat (an envelope, a tempo) are
// laid on the floor in the same projection, as the tape's page is (flat() below).

export const ART_W = 320, ART_H = 136;

export interface Note {
  at: number;  // seconds from the scene's start
  len: number; // seconds held
  pitch: number; // semitones from C4
  step?: number; // for drums: the sequencer's step
}

/** What is being played, as a scene sees it at a moment. */
export interface Env {
  t: number;       // seconds since the scene came on
  dur: number;     // how long it stays
  dt: number;      // seconds since the last frame (0 for the first)
  level: number;   // what is heard now, 0..1 (the notes' envelopes)
  notes: Note[];   // the scene's notes, for pictures that show them
  held: Note[];    // the notes sounding now
}

export interface Scene {
  id: string;
  crumb: string;           // the bottom bar: "SYNTH / GEARS"
  label: string;           // for assistive technology
  records?: boolean;       // an instrument: the tape takes a track while it plays
  drums?: boolean;         // played as drum hits, not held notes
  notes?: Note[];          // what it plays (else PHRASE)
  /** A fresh picture: called each time the scene comes on, so it may keep state between frames. */
  create(): { render(env: Env): string };
}

/** The flat screen laid on the floor: draw in screen pixels (x right, y down, 320 x 136) inside this transform and
 * it lies in the unit's 2:1 projection, its top-left corner at (ox, oy) of the art, scaled by k. Screen x runs down
 * the plane's x (to the right), screen y down its y (to the left). */
export const flat = (ox: number, oy: number, k = 1) =>
  `matrix(${k} ${k / 2} ${-k} ${k / 2} ${ox} ${oy})`;

/** The phrase an instrument plays when it names none: four notes, a little melody. */
export const PHRASE: Note[] = [
  { at: 0.4, len: 0.8, pitch: 0 },
  { at: 1.5, len: 0.6, pitch: 7 },
  { at: 2.4, len: 0.6, pitch: 3 },
  { at: 3.3, len: 1.6, pitch: 5 },
];

/** Drums at 120 BPM, sixteenths: kick, hat, snare, hat. */
export const BEAT: Note[] = Array.from({ length: 20 }, (_, k) => ({
  at: 0.5 + k * 0.25, len: 0.08, pitch: [0, 6, 2, 6][k % 4], step: k % 16,
}));

/** An instrument's level: each note's attack, decay to sustain, release. */
export function levelAt(notes: Note[], t: number, drums = false) {
  let v = 0;
  for (const n of notes) {
    if (t < n.at) continue;
    const u = t - n.at;
    if (drums) {
      v += Math.exp(-u * 9) * (n.pitch === 6 ? 0.45 : 1);
      continue;
    }
    const on = Math.min(1, u / 0.02) * (0.75 + 0.25 * Math.exp(-u * 6));
    v += u <= n.len ? on : Math.min(1, n.len / 0.02) * 0.75 * Math.exp(-(u - n.len) * 7);
  }
  return Math.min(1, v);
}
