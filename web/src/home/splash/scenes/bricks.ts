// Bricks (modules/bricks/screen.c, ported): a hand building a tower of toy bricks on a blue plate, at the module's
// initial settings (the stack: 4 on 3 on 2 on 1, ratio 2, top ratio 1, depth 13000, feedback 6000, detune 4000, mod
// sustain 9000). Follows the sound as the module does: the carrier (1) stands taller and its faces light with its
// level, the modulators swell as each note strikes and settle to their sustain, and the hand presses the top brick
// home as it gets louder, lifting it again when it stops. Lengths in the module's JIM_SUB units (1/16 pixel).
import { ART, f, hex, tint, type RGB } from "@/art/jim";
import type { Scene } from "@/home/splash/scene";
import { SKIN, handPaths } from "@/art/hand";

const SUB = 16, PX = (v: number) => v * SUB;
const FINE = 18, LINE = 22;
const CENTRE_X = PX(128), BOTTOM = PX(133), FOOT = PX(24), MARGIN = PX(6), PLATE_H = PX(4), PLATE_PITCH = PX(5);
const RAISE = PX(5), STUD_H = PX(3), CARRIER_MIN = PX(12), CARRIER_MORE = PX(8), MOD_MIN = PX(8), MOD_MORE = PX(10);
const LIFT = PX(6);
const COLOURS = [ART.blue, ART.green, ART.white, ART.orange];
const DEPTH = 13000, FEEDBACK = 6000, DETUNE = 4000, SUSTAIN = 9000;
const SPREAD = [0, -2, 2, -1];
const STUDS = [[4, 0], [2, 0], [2, 0], [1, 0]]; // the stack's: the carrier 2 x 2, the modulators at 2, the top at 1
const DECAY = 0.35; // seconds: the modulators' envelope falling to its sustain (mod decay's initial, near enough)

// The stack: one column, so the origin is fixed.
const OX = CENTRE_X, OY = BOTTOM - PLATE_H - ((FOOT + FOOT + 2 * MARGIN) >> 1);

type Pt = [number, number];
type Brick = { x: number; y: number; z: number; lx: number; ly: number; h: number };
const iso = (x: number, y: number, z: number): Pt => [(OX + x - y) / SUB, (OY + ((x + y) >> 1) - z) / SUB];
const pt = (p: Pt) => `${f(p[0])} ${f(p[1])}`;
const poly = (ps: Pt[]) => "M" + ps.map(pt).join("L") + "Z";
const stroke = (d: string, width: number, colour: RGB | string, alpha = 256) =>
  `<path d="${d}" fill="none" stroke="${typeof colour === "string" ? colour : hex(colour)}" stroke-width="${f(width / SUB)}"` +
  `${alpha < 256 ? ` stroke-opacity="${f(alpha / 256)}"` : ""} stroke-linejoin="round" stroke-linecap="round"/>`;

/** draw_box: the left face 5/8, the right 3/8, the top at its glow, then the outline and front edges in one stroke. */
function drawBox(b: Brick, colour: RGB, glow: number, width: number, alpha: number) {
  const x1 = b.x + b.lx, y1 = b.y + b.ly, top = b.z + b.h;
  const t0 = iso(b.x, b.y, top), t1 = iso(x1, b.y, top), t2 = iso(x1, y1, top), t3 = iso(b.x, y1, top);
  const b1 = iso(x1, b.y, b.z), b2 = iso(x1, y1, b.z), b3 = iso(b.x, y1, b.z);
  return `<path d="${poly([t3, t2, b2, b3])}" fill="${tint(colour, (glow * 5) >> 3)}"/>` +
    `<path d="${poly([t2, t1, b1, b2])}" fill="${tint(colour, (glow * 3) >> 3)}"/>` +
    `<path d="${poly([t0, t1, t2, t3])}" fill="${tint(colour, glow)}"/>` +
    stroke(poly([t0, t1, b1, b2, b3, t3]) + `M${pt(t3)}L${pt(t2)}L${pt(t1)}M${pt(t2)}L${pt(b2)}`, width, colour, alpha);
}

/** Whether brick c hides the point: the line from it toward the eye, along (1, 1, 1), passes through the box. */
function hides(c: Brick, x: number, y: number, z: number) {
  const lo = Math.max(c.x - x, c.y - y, c.z - z), hi = Math.min(c.x + c.lx - x, c.y + c.ly - y, c.z + c.h - z);
  return lo <= hi && hi > 0;
}

/** The studs on a brick's top: n whole and, if half, a small one; octagonal pegs, the ones bricks above hide left out. */
function studs(b: Brick, n: number, half: boolean, colour: RGB, fill: string, above: Brick[]) {
  const count = n + (half ? 1 : 0);
  if (count <= 0) return "";
  const across = Math.trunc(b.lx / FOOT);
  let rows = count <= 2 * across ? 1 : count <= 6 * across ? 2 : count <= 12 * across ? 3 : 4;
  rows = count === 4 && across === 1 ? 2 : rows;
  const per = Math.trunc((count + rows - 1) / rows), py = Math.trunc(b.ly / rows), px = Math.trunc(b.lx / per);
  const R = Math.min(PX(3), (Math.min(px, py) * 5) >> 4), top = b.z + b.h;
  const DX = [2, 1, 0, -1, -2, -1, 0, 1], DY = [0, 1, 2, 1, 0, -1, -2, -1];
  let sil = "", edges = "";
  for (let k = 0; k < count; k++) {
    const cx = b.x + px * (k % per) + (px >> 1), cy = b.y + py * Math.trunc(k / per) + (py >> 1);
    const hidden = above.some((c) => {
      for (let q = 0; q < 8; q++) if (!hides(c, cx + (q & 1 ? R : -R), cy + (q & 2 ? R : -R), top + (q & 4 ? STUD_H : 0))) return false;
      return true;
    });
    if (hidden) continue;
    const r = k === n ? R >> 1 : R, d = (r * 181) >> 8, h = k === n ? STUD_H >> 1 : STUD_H;
    const u = (v: number) => (v === 2 ? r : v === -2 ? -r : v * d);
    const ring = DX.map((dx, q) => iso(cx + u(dx), cy + u(DY[q]), top + h));
    const low = DX.map((dx, q) => iso(cx + u(dx), cy + u(DY[q]), top));
    sil += poly([ring[3], ring[4], ring[5], ring[6], ring[7], low[7], low[0], low[1], low[2], low[3]]);
    edges += `M${pt(ring[7])}L${[0, 1, 2, 3].map((q) => pt(ring[q])).join("L")}`;
  }
  return sil ? `<path d="${sil}" fill="${fill}"/>` + stroke(edges, FINE, colour) : "";
}

// The plate: blue, a faint grid across its top.
const PLATE = (() => {
  const p: Brick = { x: -MARGIN, y: -MARGIN, z: -PLATE_H, lx: FOOT + 2 * MARGIN, ly: FOOT + 2 * MARGIN, h: PLATE_H };
  let grid = "";
  for (let x = PLATE_PITCH; x < p.lx; x += PLATE_PITCH) grid += `M${pt(iso(p.x + x, p.y, 0))}L${pt(iso(p.x + x, p.y + p.ly, 0))}`;
  for (let y = PLATE_PITCH; y < p.ly; y += PLATE_PITCH) grid += `M${pt(iso(p.x, p.y + y, 0))}L${pt(iso(p.x + p.lx, p.y + y, 0))}`;
  return drawBox(p, ART.blue, 72, LINE, 200) +
    `<path d="${grid}" fill="none" stroke="${tint(ART.blue, 120)}" stroke-width="1"/>`;
})();

/** The hand (../hand.ts), holding the top brick by its top right corner (gx, gy), the thumb t px down its end. */
function hand(gx: number, gy: number, t: number) {
  const { outline, marks } = handPaths(gx, gy, t);
  return stroke(outline, LINE, SKIN) + stroke(marks, FINE, SKIN, 190);
}

/** Feedback: a loop out of the top brick's left corner and back into it, an arrowhead pointing in. */
function loop(b: Brick) {
  const r = PX(4) + ((FEEDBACK * PX(7)) >> 15), alpha = 80 + ((FEEDBACK * 176) >> 15);
  const [lx, ly] = iso(b.x, b.y + b.ly, b.z + (b.h >> 1));
  const cx = lx - 1, cy = ly, rp = r / SUB;
  return stroke(`M${f(cx)} ${f(cy - rp)}A${f(rp)} ${f(rp)} 0 0 0 ${f(cx)} ${f(cy + rp)}`, LINE, ART.orange, alpha) +
    stroke(`M${f(cx - 2)} ${f(cy + rp - 2)}L${f(cx + 1)} ${f(cy + rp)}L${f(cx - 2)} ${f(cy + rp + 2)}`, LINE, ART.orange, alpha);
}

export const bricks: Scene = {
  id: "bricks", crumb: "SYNTH / BRICKS", label: "A hand building a tower of toy bricks, pressing it home with the sound",
  records: true,
  create() {
    // The module's measures, each smoothed over about 0.2 s (follow_sound): the carriers' level, the modulators'
    // envelope, the output's level.
    let amp = 0, bright = 0, heard = 0;
    return {
      render(env) {
        const k = 1 - Math.exp(-env.dt * 4.7);
        const last = env.held.reduce((a, n) => Math.max(a, n.at), -1);
        const sus = SUSTAIN / 32767;
        const menv = last < 0 ? 0 : sus + (1 - sus) * Math.exp(-(env.t - last) / DECAY);
        amp += (env.level - amp) * k;
        bright += (menv - bright) * k;
        heard += (env.level * 0.3 - heard) * k;
        const A = Math.round(amp * 32767), B = Math.round(bright * 32767);
        const db = 20 * Math.log10(Math.max(1e-6, heard));
        const loud = Math.max(0, Math.min(256, Math.round(((db + 54) / 30) * 256)));

        const swell = Math.max(B, SUSTAIN);
        const modH = MOD_MIN + ((((DEPTH * MOD_MORE) >> 15) * (11469 + ((swell * 21299) >> 15))) >> 15);
        const carrierH = CARRIER_MIN + ((A * CARRIER_MORE) >> 15);
        const ampGlow = 96 + ((A * 104) >> 15);
        const modGlow = 96 + ((((B * A) >> 15) * 104) >> 15);

        const bs: Brick[] = [];
        let floor = 0;
        for (let op = 0; op < 4; op++) {
          const h = op === 0 ? carrierH : modH;
          bs.push({ x: 0, y: SPREAD[op] * ((DETUNE * PX(3)) >> 15), z: floor, lx: FOOT, ly: FOOT, h });
          floor += h + RAISE;
        }
        bs[3].z += ((256 - loud) * LIFT) >> 8;

        let out = PLATE;
        for (let op = 0; op < 4; op++) {
          const glow = op === 0 ? ampGlow : modGlow;
          out += drawBox(bs[op], COLOURS[op], glow, LINE, 256) +
            studs(bs[op], STUDS[op][0], !!STUDS[op][1], COLOURS[op], tint(COLOURS[op], glow), bs.slice(op + 1));
        }
        const top = bs[3];
        out += loop(top);
        const [gx, gy] = iso(top.x + top.lx, top.y, top.z + top.h);
        return out + hand(gx, gy, (top.h >> 5) + 1);
      },
    };
  },
};
