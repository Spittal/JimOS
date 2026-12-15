// Stereo (the front page's performance, the owner, 2026-12-15): two speakers, and the sound leaving each as rings, the
// phrase thrown left and right as a ping-pong delay would. Every note sounds on one side and its echo on the other a
// little later and quieter, so the two sides are heard to differ: what full stereo, end to end, is for.
import { ART, box, f, hex, planeAt, tint, type RGB } from "@/art/jim";
import { levelAt, type Note, type Scene } from "@/home/splash/scene";
import { text } from "@/home/splash/page";

const OX = 160, OY = 96;                  // the plane's origin on the art
const W = 48, H = 28;                     // a cabinet: W square, H tall
const SIDES = [                           // each speaker's corner on the plane (centres 140 px apart), and its colour
  { x: -35 - W / 2, y: 35 - W / 2, c: ART.blue, name: "L" },
  { x: 35 - W / 2, y: -35 - W / 2, c: ART.orange, name: "R" },
];
const ECHO = 0.32, AGAIN = 0.55;          // the echo: seconds later, and its level
const SPEED = 40, LIFE = 1.1;             // a ring: plane pixels a second, and seconds it lasts (gone by the edge)

const PLAYED: Note[] = [
  { at: 0.3, len: 0.3, pitch: 0 }, { at: 0.95, len: 0.3, pitch: 7 }, { at: 1.6, len: 0.3, pitch: 3 },
  { at: 2.25, len: 0.3, pitch: 5 }, { at: 2.9, len: 0.3, pitch: 12 }, { at: 3.55, len: 0.3, pitch: 10 },
  { at: 4.2, len: 0.6, pitch: 7 },
];
// What each side plays: the notes alternate, and each one's echo goes to the other side.
const HITS = PLAYED.flatMap((n, k) => [
  { side: k % 2, at: n.at, level: 1, note: n },
  { side: 1 - (k % 2), at: n.at + ECHO, level: AGAIN, note: { ...n, at: n.at + ECHO } },
]);
const notesOn = (side: number) => HITS.filter((h) => h.side === side).map((h) => ({ ...h.note, len: h.note.len * h.level }));

const centre = (s: (typeof SIDES)[number]) => [s.x + W / 2, s.y + W / 2] as const;
const ring = (cx: number, cy: number, r: number, c: RGB, alpha: number, width: number) =>
  `<circle cx="${f(cx)}" cy="${f(cy)}" r="${f(r)}" fill="none" stroke="${hex(c)}" stroke-opacity="${f(alpha)}" ` +
  `stroke-width="${width}" vector-effect="non-scaling-stroke"/>`;

export const stereo: Scene = {
  id: "stereo", crumb: "JIMOS / STEREO", label: "Two speakers, the sound thrown from one to the other", notes: PLAYED,
  create() {
    const sides = SIDES.map((s) => ({ ...s, notes: notesOn(SIDES.indexOf(s)), level: 0 }));
    const cabinets = sides.map((s) => {
      const b = box(s.x, s.y, 0, W, W, H, [0x3a, 0x3a, 0x3a], 256, OX, OY);
      return b.faces.map((q) => `<path d="${q.d}" fill="${q.fill}"/>`).join("") +
        `<path d="${b.lines}" fill="none" stroke="#6a6a6a" stroke-width="0.8" stroke-linejoin="round"/>`;
    });
    return {
      render(env) {
        const top = planeAt(OX, OY - H);
        // The floor's labels first, the rings over everything: sound isn't hidden by the boxes.
        let out = `<g transform="${planeAt(OX, OY)}">` +
          sides.map((s) => text(s.x + W / 2 - 5, s.y + W + 6, 2, s.name, tint(s.c, 220))).join("") + "</g>";
        let waves = "";
        sides.forEach((s, k) => {
          const heard = levelAt(s.notes, env.t);
          s.level += (heard - s.level) * (1 - Math.exp(-env.dt * (heard > s.level ? 50 : 8)));
          const [cx, cy] = centre(s);
          // The cone: its rim, and its middle pushed out as loud as it is.
          out += cabinets[k] + `<g transform="${top}">` +
            ring(cx, cy, 17, [0x8a, 0x8a, 0x8a], 1, 1) +
            `<circle cx="${cx}" cy="${cy}" r="${f(7 + s.level * 5)}" fill="${tint(s.c, 90 + s.level * 166)}"/>` +
            ring(cx, cy, 11 + s.level * 3, s.c, 0.35 + s.level * 0.65, 1) + "</g>";
          for (const h of HITS) {
            const age = env.t - h.at;
            if (h.side !== k || age < 0 || age > LIFE) continue;
            for (let j = 0; j < 3; j++) {               // three crests a hit, a little apart
              const a = age - j * 0.09;
              if (a < 0) continue;
              const fade = (1 - a / LIFE) ** 1.5 * h.level * (1 - j * 0.25);
              waves += ring(cx, cy, 18 + a * SPEED, s.c, fade, 1.5);
            }
          }
        });
        return out + `<g transform="${top}">${waves}</g>`;
      },
    };
  },
};
