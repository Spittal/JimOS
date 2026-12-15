// Effects (the front page's performance, the owner, 2026-12-15): a synth and three effects after it, a block each, in
// a row; each note leaves the synth and passes through the three in turn, each lighting as it hears it, the delay
// repeating it and the reverb holding it longest. Several effects on one synth, and room to spare.
import { ART, box, f, planeAt, tint, type RGB } from "@/art/jim";
import { PHRASE, levelAt, type Note, type Scene } from "@/home/splash/scene";
import { text } from "@/home/splash/page";

const OX = 88, OY = 26, W = 36, H = 12, GAP = 50;  // a block every GAP along x: the chain runs down the floor
const CHAIN: Array<{ name: string; c: RGB; after: number; tail: number }> = [
  { name: "gears", c: ART.blue, after: 0, tail: 1 },
  { name: "drive", c: ART.green, after: 0.12, tail: 1 },
  { name: "delay", c: ART.white, after: 0.24, tail: 1 },
  { name: "reverb", c: ART.orange, after: 0.36, tail: 2.5 },
];
const REPEATS = [0, 0.3, 0.6], AGAIN = 0.5;     // the delay's echoes: seconds after, each at half the last
const TRAVEL = 0.12;                            // seconds from one block to the next

// Each block's centre on the plane.
const at = (k: number) => [W / 2 + k * GAP, W / 2] as const;

/** What a block hears: the notes from the synth, after the drive, the delay's repeats from the delay on. */
function heard(k: number, notes: Note[]): Note[] {
  const { after, tail } = CHAIN[k];
  const times = k >= 2 ? REPEATS : [0];
  return times.flatMap((d, j) => notes.map((n) => ({ ...n, at: n.at + after + d, len: n.len * tail * AGAIN ** j })));
}

export const effects: Scene = {
  id: "effects", crumb: "JIMOS / EFFECTS", label: "A synth and three effects in a row, each note passing through them", notes: PHRASE,
  create() {
    const lv = CHAIN.map(() => 0);
    const cords = CHAIN.slice(1).map((_, k) => {
      const [ax, ay] = at(k), [bx, by] = at(k + 1);
      return { ax, ay, bx, by };
    });
    return {
      render(env) {
        let floor = `<g transform="${planeAt(OX, OY)}">`;
        for (const c of cords) floor += `<path d="M${f(c.ax)} ${f(c.ay)}L${f(c.bx)} ${f(c.by)}" stroke="#3a3a3a" stroke-width="2" vector-effect="non-scaling-stroke"/>`;
        // The sound on its way: a spark along each cord as a note (or a repeat) goes by.
        for (let k = 0; k < cords.length; k++) {
          const c = cords[k], from = CHAIN[k], to = CHAIN[k + 1];
          for (const n of heard(k, env.notes)) {
            const u = (env.t - n.at - (to.after - from.after - TRAVEL)) / TRAVEL;
            if (u < 0 || u > 1) continue;
            const x = c.ax + (c.bx - c.ax) * u, y = c.ay + (c.by - c.ay) * u;
            floor += `<circle cx="${f(x)}" cy="${f(y)}" r="3" fill="${tint(to.c, 256)}"/>`;
          }
        }
        floor += "</g>";
        let blocks = "";
        CHAIN.forEach((b, k) => {
          const v = levelAt(heard(k, env.notes), env.t);
          lv[k] += (v - lv[k]) * (1 - Math.exp(-env.dt * (v > lv[k] ? 40 : 6)));
          const rise = lv[k] * 4, [cx, cy] = at(k);
          const bx = box(cx - W / 2, cy - W / 2, 0, W, W, H + rise, b.c, 70 + lv[k] * 150, OX, OY);
          blocks += bx.faces.map((q) => `<path d="${q.d}" fill="${q.fill}"/>`).join("") +
            `<path d="${bx.lines}" fill="none" stroke="${bx.stroke}" stroke-width="0.8" stroke-linejoin="round"/>` +
            `<g transform="${planeAt(OX, OY - H - rise)}">` +
            text(cx - W / 2 + 2, cy - 4, 1, b.name, "#000") + "</g>";
        });
        return floor + blocks;
      },
    };
  },
};
