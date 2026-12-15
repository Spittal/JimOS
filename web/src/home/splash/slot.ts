// A stage's turns (the owner, 2026-12-14): scenes one after another, each `turn` seconds, the splash's slots and the
// front page's feature pictures alike. Each scene keeps its own state (as the module does on the unit), so it is
// stepped frame by frame, from a fresh picture each time it comes on.
import { BEAT, PHRASE, levelAt, type Scene } from "@/home/splash/scene";

export const notesOf = (s: Scene) => s.notes ?? (s.drums ? BEAT : PHRASE);

/** One slot: its scenes in turn, `offset` seconds ahead. Gives the scene showing at a time, and its picture. */
export function slot(scenes: Scene[], turn: number, offset = 0) {
  let shown = -1, pic: ReturnType<Scene["create"]>;
  return (time: number, dt: number) => {
    const k = Math.floor((time + offset) / turn), t = time + offset - k * turn;
    const scene = scenes[k % scenes.length], notes = notesOf(scene);
    if (k !== shown) { shown = k; pic = scene.create(); }
    const held = notes.filter((n) => t >= n.at && t < n.at + n.len);
    const svg = pic!.render({ t, dur: turn, dt, notes, held, level: levelAt(notes, t, scene.drums) });
    return { key: k, t, scene, svg, held: held.map((n) => 60 + n.pitch) }; // MIDI: C4 is 60
  };
}

/** A clock stepped from 0 to `t` at 30 frames a second, and its frame there: the server's picture, and a held one. */
export function stepTo<F>(step: (time: number, dt: number) => F, t: number) {
  for (let u = 0; u < t; u += 1 / 30) step(u, u ? 1 / 30 : 0);
  return step(t, 1 / 30);
}
