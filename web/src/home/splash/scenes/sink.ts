// Sink (modules/sink/screen.c, ported): a block of counter with a round basin and a square-piped tap over it, at the
// module's initial settings (sync 12000, the saw, bright 22000, sweep 9000). Follows the sound as the module does:
// the stream's ripples are the sound's wave (the slave's cycles in each master cycle, torn where the master restarts
// it, closer as each note's sweep pushes the slave up), the stream thickens and falls as it gets louder, the rings
// spread and the swirl turns with it, drops splash while it sounds; silent, the water stands still. In pixels.
import { f, hex, tint, type RGB } from "@/art/jim";
import type { Scene } from "@/home/splash/scene";

const PORCELAIN: RGB = [0xa8, 0xb4, 0xc4];
const BLUE: RGB = [0x5b, 0x8d, 0xff], GREEN: RGB = [0x1f, 0xe3, 0x9a], WHITE: RGB = [0xee, 0xee, 0xee];
const ORANGE: RGB = [0xff, 0xa6, 0x00];
const FINE = 18 / 16, LINE = 22 / 16, RIM = 30 / 16;
const OX = 160, OY = 74, BASIN = 32, DEEP = 6, REACH = 21, TAP_X = -40, TAP_Z = 34;
const STREAM_X = OX, STREAM_TOP = OY - TAP_Z + 5, STREAM_END = OY + DEEP, PERIOD = 30;
const POOL_X = OX, POOL_Y = OY + DEEP;
const RX = (r: number) => (r * 362) / 256, RY = (r: number) => (r * 181) / 256;
const SYNC = (12000 * 36 * 256) / 32768, SWEEP_AMOUNT = (9000 * 36 * 256) / 32768; // 1/256 semitone
const SHAPE = 0, BRIGHT = 22000, SWEEP = 9000;
const SWEEP_TAU = 0.14; // the sweep's decay at its initial 14000, seconds

type Pt = [number, number];
const TURN = 2 * Math.PI;
const iso = (x: number, y: number, z: number): Pt => [OX + x - y, OY + (x + y) / 2 - z];
const pt = (p: Pt) => `${f(p[0])} ${f(p[1])}`;
const poly = (ps: Pt[], closed = true) => "M" + ps.map(pt).join("L") + (closed ? "Z" : "");
const stroke = (d: string, colour: RGB, width: number, alpha = 256) =>
  `<path d="${d}" fill="none" stroke="${hex(colour)}" stroke-width="${f(width)}"` +
  `${alpha < 256 ? ` stroke-opacity="${f(alpha / 256)}"` : ""} stroke-linejoin="round" stroke-linecap="round"/>`;
const fill = (d: string, colour: string) => `<path d="${d}" fill="${colour}"/>`;

/** An ellipse's arc from turn a0 over span, as n segments. */
const ellipse = (cx: number, cy: number, rx: number, ry: number, a0: number, span: number, n: number, closed: boolean) =>
  poly(Array.from({ length: n + 1 }, (_, k): Pt => {
    const a = (a0 + (span * k) / n) * TURN;
    return [cx + rx * Math.cos(a), cy + ry * Math.sin(a)];
  }), closed);

/** jim_iso_draw_box. */
function isoBox(x: number, y: number, z: number, lx: number, ly: number, h: number, colour: RGB, glow: number, width: number) {
  const x1 = x + lx, y1 = y + ly, top = z + h;
  const t0 = iso(x, y, top), t1 = iso(x1, y, top), t2 = iso(x1, y1, top), t3 = iso(x, y1, top);
  const b1 = iso(x1, y, z), b2 = iso(x1, y1, z), b3 = iso(x, y1, z);
  return fill(poly([t3, t2, b2, b3]), tint(colour, (glow * 5) / 8)) + fill(poly([t2, t1, b1, b2]), tint(colour, (glow * 3) / 8)) +
    fill(poly([t0, t1, t2, t3]), tint(colour, glow)) +
    stroke(poly([t0, t1, b1, b2, b3, t3]) + `M${pt(t3)}L${pt(t2)}L${pt(t1)}M${pt(t2)}L${pt(b2)}`, colour, width);
}

// The counter and the basin in it (its wall, the water, the rim, the water's far edge), then the tap and its lever.
const BASIN_ART = (() => {
  const rx = RX(BASIN), ry = RY(BASIN);
  const water: Pt[] = [];
  for (let k = 0; k < 36; k++) {
    const a = k / 36, s = Math.sin(a * TURN);
    let y = OY + ry * s;
    if (a >= 0.5) y = Math.min(y + DEEP, OY - ry * s);
    water.push([OX + rx * Math.cos(a * TURN), y]);
  }
  return isoBox(-50, -40, -10, 100, 80, 10, PORCELAIN, 84, LINE) +
    fill(ellipse(OX, OY, rx, ry, 0, 1, 40, true), tint(PORCELAIN, 30)) + fill(poly(water), tint(BLUE, 34)) +
    stroke(ellipse(OX, OY, rx, ry, 0, 1, 40, true), PORCELAIN, RIM) +
    stroke(ellipse(OX, OY + DEEP, rx, ry, 0.5 + 0x0a000000 / 2 ** 32, 0.5 - 0x14000000 / 2 ** 32, 18, false), PORCELAIN, FINE, 150);
})();
const TAP_ART = (() => {
  const angle = (40 + (SHAPE / 32768) * 120) / 360;
  const pivot = iso(TAP_X, 0, TAP_Z + 8);
  const end = iso(TAP_X + 18 * Math.cos(angle * TURN), 18 * Math.sin(angle * TURN), TAP_Z + 8);
  return isoBox(TAP_X - 3, -3, 0, 6, 6, TAP_Z, PORCELAIN, 150, LINE) + isoBox(-3, -3, TAP_Z - 5, 6, 6, 5, PORCELAIN, 150, LINE) +
    isoBox(TAP_X - 3, -3, TAP_Z, 46 - TAP_X - 40, 6, 6, PORCELAIN, 150, LINE) +
    stroke(`M${f(pivot[0])} ${f(pivot[1] + 2)}L${pt(pivot)}L${pt(end)}`, GREEN, RIM) +
    `<circle cx="${f(end[0])}" cy="${f(end[1])}" r="2.6" fill="${tint(GREEN, 110)}" stroke="${hex(GREEN)}" stroke-width="${f(LINE)}"/>`;
})();

/** The wave at phase u (0..1), -1..1: the saw rising, the triangle falling then rising, a line between. */
const waveAt = (u: number, shape: number) => {
  const saw = -1 + 2 * u, tri = u < 0.5 ? 1 - 4 * u : -3 + 4 * u;
  return saw + (tri - saw) * shape;
};

/** One edge of the stream: master cycle after master cycle, each the slave's wave over `ratio` of its cycles,
 * exact at each corner and clipped to the stream's length. q is in master periods down from the spout. */
function streamEdge(side: number, half: number, amp: number, ratio: number, shape: number, scroll: number) {
  const endQ = (STREAM_END - STREAM_TOP) / PERIOD;
  const ps: Pt[] = [];
  const point = (q: number, w: number) => {
    const y = STREAM_TOP + q * PERIOD;
    const grow = Math.max(0, Math.min(1, (y - STREAM_TOP) / 10)); // smooth out of the spout
    ps.push([STREAM_X + side * half + w * amp * grow, y]);
  };
  let lastQ = -Infinity, lastW = 0;
  const corner = (q: number, w: number) => {
    const q0 = lastQ, w0 = lastW;
    lastQ = q; lastW = w;
    if (q < 0 || q0 > endQ || q0 === -Infinity) return;
    if (q0 < 0 && q > q0) point(0, w0 + ((w - w0) * -q0) / (q - q0));
    if (q > endQ) {
      if (q > q0) point(endQ, w0 + ((w - w0) * (endQ - q0)) / (q - q0));
      return;
    }
    point(q, w);
  };
  const cl = 1 / Math.max(1, Math.min(16, ratio));
  for (let m = -(scroll % 1); m < endQ; m += 1) {
    for (let i = 0; ; i++) {
      const at = i * cl;
      if (at >= 1) break;
      corner(m + at, waveAt(0, shape));
      const mid = at + cl / 2;
      if (mid >= 1) { corner(m + 1, waveAt((1 - at) / cl, shape)); break; }
      corner(m + mid, waveAt(0.5, shape));
      const end = at + cl;
      if (end >= 1) { corner(m + 1, waveAt(Math.min(0.99998, 0.5 + (1 - mid) / cl), shape)); break; }
      corner(m + end, waveAt(0.99998, shape));
    }
  }
  return ps.length ? poly(ps, false) : "";
}

function hash(x: number) {
  x = Math.imul(x >>> 0, 0x9e3779b1) >>> 0;
  x = (x ^ (x >>> 15)) >>> 0;
  x = Math.imul(x, 0x85ebca77) >>> 0;
  return (x ^ (x >>> 13)) >>> 0;
}

/** loudness(): what is heard, 0..256, -54 dB to -24 dB of the smoothed output level. */
const loudness = (heard: number) => Math.max(0, Math.min(256, Math.round(((20 * Math.log10(Math.max(1e-6, heard)) + 54) / 30) * 256)));

export const sink: Scene = {
  id: "sink", crumb: "SYNTH / SINK", label: "A tap pouring into a basin, its stream rippling with the sound's wave",
  records: true,
  create() {
    let heard = 0, offset = SYNC, scroll = 0, swirl = 0;
    return {
      render(env) {
        // follow_sound: the level over about 0.2 s, the slave's offset (with its sweep) over about 50 ms.
        const k = 1 - Math.exp(-env.dt * 4.7);
        heard += (env.level * 0.12 - heard) * k;
        const last = env.held.reduce((a, n) => Math.max(a, n.at), -1);
        const target = last < 0 ? SYNC : Math.min(60 * 256, SYNC + SWEEP_AMOUNT * Math.exp(-(env.t - last) / SWEEP_TAU));
        offset += (target - offset) * (1 - Math.exp(-env.dt * 18.8));
        const loud = loudness(heard);
        const off = loud > 0 ? offset : SYNC;
        const ratio = 2 ** (off / 3072);
        // idle: the water falls and the swirl turns as fast as it is loud, the fall at most eight ripples a second.
        if (loud > 0) {
          const speed = Math.min(8 + loud / 8, (8 * PERIOD) / Math.max(1, ratio));
          scroll += (env.dt * speed) / PERIOD;
          swirl += (env.dt * 44100 * ((((SWEEP >> 7) * loud) >> 4) * 12)) / 2 ** 32;
        }

        let out = BASIN_ART;
        // The swirl (orange): two arms turning round where the water lands.
        const reach = 6 + ((REACH - 6) * SWEEP) / 32768;
        let arms = "";
        for (let arm = 0; arm < 2; arm++) {
          const ps: Pt[] = [];
          for (let j = 0; j <= 14; j++) {
            const r = 3 + ((reach - 3) * j) / 14, a = (swirl + arm / 2 + (j * 0x06000000) / 2 ** 32) * TURN;
            ps.push([POOL_X + RX(r) * Math.cos(a), POOL_Y + RY(r) * Math.sin(a)]);
          }
          arms += poly(ps, false);
        }
        out += stroke(arms, ORANGE, LINE, SWEEP >= 6554 ? 230 : (SWEEP * 230) / 6554);
        // The rings (white): spreading from where the stream lands with the fall's clock, born small, fading out.
        const strength = 40 + (BRIGHT * 200) / 32768, phase = (scroll * 0.75) % 1;
        for (let j = 0; j < 3; j++) {
          const t = (j / 3 + phase) % 1, r = 3 + (REACH - 3) * t;
          const alpha = (strength * Math.min(t < 0.125 ? t * 2048 : 256, (1 - t) * 256)) / 256;
          if (alpha >= 8) out += stroke(ellipse(POOL_X, POOL_Y, RX(r), RY(r), 0, 1, 24, true), WHITE, FINE, alpha);
        }
        out += TAP_ART;
        // The stream (blue): two edges rippling with the wave, thicker as it is louder.
        const half = 1.2 + (3 * loud) / 256, amp = 3.5 + (2 * loud) / 256;
        out += stroke(streamEdge(-1, half, amp, ratio, SHAPE / 32768, scroll) + streamEdge(1, half, amp, ratio, SHAPE / 32768, scroll),
          BLUE, LINE, loud ? 256 : 200);
        // The splash (white): drops each flying a parabola in its own time, while it sounds.
        if (loud >= 8) {
          const drops = 2 + ((BRIGHT * 8 + 16384) >> 15), clock = Math.floor(env.t * 44100);
          let d = "";
          for (let j = 0; j < drops; j++) {
            const r = hash(0x51ab + j * 7919), period = 9000 + (r & 8191);
            const u = ((clock + (r >>> 13)) % period) / period;
            const side = ((r >>> 7) & 63) - 32, high = 5 + ((14 * loud) / 256) * (((r >>> 20) & 255) / 255);
            const x = STREAM_X + side * u * 0.75, y = STREAM_END - high * 4 * u * (1 - u);
            d += `M${f(x - 0.3)} ${f(y)}L${f(x + 0.3)} ${f(y)}`;
          }
          out += stroke(d, WHITE, 2, 240);
        }
        return out;
      },
    };
  },
};
