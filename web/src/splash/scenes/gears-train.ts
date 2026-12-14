// The gear train as modules/gears/screen.c places and draws it, ported for the splash: the same train, teeth, camera,
// widths and light, at the module's initial settings (the saw's teeth, cutoff 14000, detune 9000, resonance 12000).
// Lengths are the module's JIM_SUB units (1/16 pixel) until the end, where they become pixels.

import { ART, type RGB, f, poly, tint } from "../../lib/jim";

const SUB = 16;
const PX = (v: number) => v * SUB;
const CENTRE_X = PX(160), CENTRE_Y = PX(68), MARGIN = PX(10), ZOOM_MAX = 512;
const ART_W = 320, ART_ROWS = 136;
const PER_TOOTH = 6;
const EDGE = 20, ONE = 22, AXLE = 26, RIM = 30;
const TOP_STILL = 104, TOP_MORE = 72, WALL_LIT = 176, WALL_SHADE = 104;

// The module's initial picture (gears.c's params, as picture_of turns them).
const CUTOFF = 14000, DETUNE = Math.trunc((Math.trunc((9000 * 573) / 32768) * 32768) / 573), RESONANCE = 12000;

export interface Gear {
  x: number; y: number; radius: number; depth: number; height: number; teeth: number;
  angle: number; // 1/65536 turn, at spin 0
  rate: number;  // its turn for each of the driver's
  driver: boolean; alpha: number;
}

/** screen.c's place(): the driver, then a gear per step of the cutoff, each smaller, zig-zagging with the detune. */
export function place(): Gear[] {
  const jitter = [3, -5, 7, -2, 4, -6, 1];
  const followers = 32768 + CUTOFF * 5;
  const count = (followers + 32767) >> 15, part = followers & 32767;
  const train: Gear[] = [{ x: 0, y: 0, radius: PX(30), depth: PX(8), height: PX(12), teeth: 14, angle: 0, rate: 1, driver: true, alpha: 256 }];
  let across = 0;
  for (let k = 1; k <= count; k++) {
    const a = train[k - 1];
    const radius = Math.max(PX(9), (a.radius * 189) >> 8);
    const teeth = Math.max(7, Math.trunc((radius * 10 + 176) / 352));
    const depth = Math.max(56, (radius * 225) >> 10);
    const dist = a.radius + radius + ((a.depth + depth) >> 1) + PX(1) / 2;
    const off = ((k & 1 ? 1 : -1) * DETUNE * PX(28) + jitter[k - 1] * DETUNE * 10) >> 15;
    const s = Math.max(-27853, Math.min(27853, Math.trunc(((off - across) * 32768) / dist)));
    const bend = Math.asin(s / 32768) / (2 * Math.PI); // turns
    const theta = bend - 1 / 8;
    across += Math.trunc(dist * Math.sin(2 * Math.PI * bend));
    const t16 = Math.round(theta * 65536);
    // Meshed: a tip meets a root (the triangle's half-tooth offset is zero for the saw).
    const angle = Math.trunc(-((t16 + a.angle) * a.teeth) / teeth) - t16 - 32768;
    train.push({
      x: a.x + dist * Math.cos(2 * Math.PI * theta), y: a.y + dist * Math.sin(2 * Math.PI * theta),
      radius, depth, height: PX(12), teeth, angle, rate: (-a.rate * a.teeth) / teeth, driver: false,
      alpha: k === count && part ? part >> 7 : 256,
    });
  }
  return train;
}

/** gears_picture_aim: the camera that frames the train in the art with a margin, at most 2x. */
export function aim(train: Gear[]) {
  let left = Infinity, right = -Infinity, top = Infinity, bottom = -Infinity;
  for (const g of train) {
    const r = g.radius + g.depth, sx = g.x - g.y, sy = (g.x + g.y) / 2;
    const hw = r * Math.SQRT2, hh = r / Math.SQRT2;
    left = Math.min(left, sx - hw); right = Math.max(right, sx + hw);
    top = Math.min(top, sy - hh - g.height); bottom = Math.max(bottom, sy + hh);
  }
  const fitW = ((PX(ART_W) - 2 * MARGIN) * 256) / (right - left);
  const fitH = ((PX(ART_ROWS) - 2 * MARGIN) * 256) / (bottom - top);
  return { zoom: Math.min(ZOOM_MAX, Math.floor(Math.min(fitW, fitH))), x: (left + right) / 2, y: (top + bottom) / 2 };
}

/** The drawing, in pixels: each gear's outline in its own plane (to turn there), its place and its light. */
export function gearsArt() {
  const train = place();
  const view = aim(train);
  const k = view.zoom / 256;
  const screen = (x: number, y: number, z: number): [number, number] =>
    [(CENTRE_X + (x - y - view.x) * k) / SUB, (CENTRE_Y + ((x + y) / 2 - z - view.y) * k) / SUB];
  const widened = (w: number) => (w * (256 + view.zoom)) / 512 / SUB;
  const ring = (r: number, n: number) =>
    poly(Array.from({ length: n }, (_, i) => [r * Math.cos((2 * Math.PI * i) / n) / SUB, r * Math.sin((2 * Math.PI * i) / n) / SUB]));

  const gears = train.map((g, i) => {
    const colour: RGB = g.driver ? ART.blue : ART.green;
    // The saw's teeth: each tooth's six points rise evenly from the root to the tip, then drop.
    const pts: Array<[number, number]> = [];
    for (let t = 0; t < g.teeth; t++) {
      for (let j = 0; j < PER_TOOTH; j++) {
        const r = g.radius + (g.depth * j) / PER_TOOTH;
        const a = 2 * Math.PI * (t / g.teeth + j / PER_TOOTH / g.teeth);
        pts.push([(r * Math.cos(a)) / SUB, (r * Math.sin(a)) / SUB]);
      }
    }
    const hub = (g.radius * 19005) / 32768, axle = (g.radius * 5243) / 32768;
    const spokes = [0, 1, 2].map((s) => {
      const a = (2 * Math.PI * s) / 3;
      return `M${f((axle * Math.cos(a)) / SUB)} ${f((axle * Math.sin(a)) / SUB)}L${f((hub * Math.cos(a)) / SUB)} ${f((hub * Math.sin(a)) / SUB)}`;
    }).join("");
    const glow = (TOP_STILL * g.alpha) / 256, loud = ((TOP_STILL + TOP_MORE / 2) * g.alpha) / 256;
    const top = (v: number) => tint(colour, g.driver ? v : (((v * 3) / 2) * RESONANCE) / 32768);
    return {
      i, driver: g.driver, alpha: g.alpha / 256,
      base: screen(g.x, g.y, 0), top: screen(g.x, g.y, g.height),
      drop: (g.height * k) / SUB,
      angle: (-360 * g.angle) / 65536, rate: g.rate,
      outline: poly(pts), hub: ring(hub, 16), axle: ring(axle, 8), spokes,
      colour: tint(colour, 256), lit: tint(colour, (WALL_LIT * g.alpha) / 256), shade: tint(colour, (WALL_SHADE * g.alpha) / 256),
      still: top(glow), loud: top(loud),
      depth: g.x + g.y,
    };
  });
  return {
    k, gears: [...gears].sort((a, b) => a.depth - b.depth),
    widths: { rim: widened(RIM), one: widened(ONE), edge: widened(EDGE), axle: widened(AXLE) },
    size: [ART_W, ART_ROWS] as const,
  };
}
