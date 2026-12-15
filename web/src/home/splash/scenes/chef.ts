// Chef (modules/chef/chef.c's visual, ported): four pans on the stove, one an encoder's band, at the golden's heat
// (low +29 dB, mid +10 dB, hi-mid +30 dB, high off): the big skillet, the wok, the small pan, the griddle, each over
// its burner. The module draws them in its own perspective; here the stove is the unit's: the burners stand in a row
// along the floor's x, each rim a circle in the 2:1 projection, the griddle a slab. What follows the sound: each
// band's heat (its level smoothed over 0.2 s, through the module's curve, times its drive) sets how much its pan
// sizzles, bubbles swelling and popping, steam rising, the flames flickering, and how fast; silence, still pans.
import { at, box, f, hex, tint, type RGB } from "@/art/jim";
import type { Scene } from "@/home/splash/scene";

const TINT: RGB[] = [[0x5b, 0x8d, 0xff], [0x1f, 0xe3, 0x9a], [0xee, 0xee, 0xee], [0xff, 0xa6, 0x00]];
const FADED: RGB[] = [[0x22, 0x35, 0x60], [0x0b, 0x55, 0x3a], [0x59, 0x59, 0x59], [0x60, 0x3e, 0x00]];
const DRIVE = [31987, 17164, 32767, 0]; // +29, +10, +30 dB, off (-12 dB to +30 dB over Q15)
// The bands' share of the sound, as octaves under the clipper's knee at the phrase's level: the golden's sizzle.
const UNDER = [-0.25, -1.94, -0.85, 0];

interface Shape { rx: number; depth: number; bottom: number; handle: number; square: boolean }
const SHAPES: Shape[] = [
  { rx: 26, depth: 9, bottom: 22, handle: 16, square: false }, // blue: the big skillet, heavy and wide
  { rx: 21, depth: 17, bottom: 0, handle: 16, square: false }, // green: the wok, a deep round bowl
  { rx: 15, depth: 6, bottom: 12, handle: 19, square: false }, // white: the small round pan
  { rx: 23, depth: 3, bottom: 0, handle: 12, square: true },   // orange: the square griddle
];
const P = 52, LIFT = 9, RISE = 34; // burners apart (plane px), the pans' bottoms over them, the steam's climb

const hash = (k: number, n: number) => {
  let h = (Math.imul(k, 0x9e3779b1) ^ Math.imul(n, 0x85ebca77)) >>> 0;
  h = (h ^ (h >>> 15)) >>> 0;
  h = Math.imul(h, 0x2c1b3c6d) >>> 0;
  return (h ^ (h >>> 12)) >>> 0;
};
// The stove under the burners, a slab as jim_iso_draw_box draws one (plane px; its top the floor the burners are on).
const STOVE = { x: -26, y: -24, w: 3 * P + 52, d: 48, h: 6 };
const GREY: RGB = [0x84, 0x82, 0x84];

const KAPPA = 0.5523;
const ellipse = (cx: number, cy: number, rx: number, ry: number) => {
  const kx = rx * KAPPA, ky = ry * KAPPA, n = (v: number) => f(v);
  return `M${n(cx + rx)} ${n(cy)}C${n(cx + rx)} ${n(cy + ky)} ${n(cx + kx)} ${n(cy + ry)} ${n(cx)} ${n(cy + ry)}` +
    `C${n(cx - kx)} ${n(cy + ry)} ${n(cx - rx)} ${n(cy + ky)} ${n(cx - rx)} ${n(cy)}` +
    `C${n(cx - rx)} ${n(cy - ky)} ${n(cx - kx)} ${n(cy - ry)} ${n(cx)} ${n(cy - ry)}` +
    `C${n(cx + kx)} ${n(cy - ry)} ${n(cx + rx)} ${n(cy - ky)} ${n(cx + rx)} ${n(cy)}Z`;
};
const stroke = (d: string, c: RGB, w: number, alpha = 256) =>
  `<path d="${d}" fill="none" stroke="${hex(c)}" stroke-width="${f(w / 16)}" stroke-linejoin="round" stroke-linecap="round"${alpha < 256 ? ` stroke-opacity="${f(Math.max(0, alpha) / 256)}"` : ""}/>`;

/** A pan's place: its burner's centre on the screen, and its rim's. */
function placeOf(b: number) {
  const s = SHAPES[b], cx = b * P, base = (b * P) / 2, ry = s.rx / 2;
  const rim = base - LIFT - (s.depth + (s.square ? 0 : s.bottom ? ry / 2 : 0));
  return { s, cx, base, ry, rim };
}

/** The pan, never changing: the body (filled dark, so the flames go behind it), the rim, the handle. */
function pan(b: number) {
  const { s, cx, ry, rim } = placeOf(b), c = TINT[b];
  if (s.square) {
    // The griddle: a square slab lying on the stove, lit as the unit lights a box, the ridges faded across it.
    const a = s.rx / 2, top = rim, t = s.depth;
    const q = (x: number, y: number, z: number) => `${f(cx + x - y)} ${f(top + (x + y) / 2 - z)}`;
    const faces = `<path d="M${q(-a, a, 0)}L${q(a, a, 0)}L${q(a, a, -t)}L${q(-a, a, -t)}Z" fill="${tint(c, 50)}"/>` +
      `<path d="M${q(a, -a, 0)}L${q(a, a, 0)}L${q(a, a, -t)}L${q(a, -a, -t)}Z" fill="${tint(c, 30)}"/>` +
      `<path d="M${q(-a, -a, 0)}L${q(a, -a, 0)}L${q(a, a, 0)}L${q(-a, a, 0)}Z" fill="${tint(c, 34)}"/>`;
    let ridges = "";
    for (let k = -2; k <= 2; k++) ridges += `M${q((k * a * 2) / 6, -a * 0.8, 0)}L${q((k * a * 2) / 6, a * 0.8, 0)}`;
    const outline = `M${q(-a, -a, 0)}L${q(a, -a, 0)}L${q(a, a, 0)}L${q(-a, a, 0)}ZM${q(-a, a, 0)}L${q(-a, a, -t)}L${q(a, a, -t)}L${q(a, -a, -t)}L${q(a, -a, 0)}M${q(a, a, 0)}L${q(a, a, -t)}` +
      `M${q(0, -a, 0)}L${q(0, -a - s.handle, 2)}`;
    return faces + stroke(ridges, FADED[b], 22) + stroke(outline, c, 30);
  }
  let body = `M${f(cx - s.rx)} ${f(rim)}`;
  if (s.bottom) {
    const brx = s.bottom;
    body += `L${f(cx - brx)} ${f(rim + s.depth)}C${f(cx - brx / 2)} ${f(rim + s.depth + (ry * 2) / 3)} ${f(cx + brx / 2)} ${f(rim + s.depth + (ry * 2) / 3)} ${f(cx + brx)} ${f(rim + s.depth)}L${f(cx + s.rx)} ${f(rim)}`;
  } else {
    body += `C${f(cx - s.rx)} ${f(rim + (s.depth * 3) / 4)} ${f(cx - s.rx / 2)} ${f(rim + s.depth)} ${f(cx)} ${f(rim + s.depth)}` +
      `C${f(cx + s.rx / 2)} ${f(rim + s.depth)} ${f(cx + s.rx)} ${f(rim + (s.depth * 3) / 4)} ${f(cx + s.rx)} ${f(rim)}`;
  }
  const loop = s.bottom ? "" : `M${f(cx - s.rx - 1)} ${f(rim - 1)}C${f(cx - s.rx - 6)} ${f(rim - 2)} ${f(cx - s.rx - 6)} ${f(rim + 4)} ${f(cx - s.rx)} ${f(rim + 3)}`;
  // The handle: from the rim's far right, along the floor's -y (up and to the right, as the module draws it).
  const r = s.rx / Math.SQRT2, hx = cx + r, hy = rim - r / 2;
  const handle = `M${f(hx)} ${f(hy)}L${f(hx + s.handle)} ${f(hy - s.handle / 2)}`;
  return `<path d="${body}Z" fill="${tint(c, 34)}"/>` + stroke(body + loop + handle, c, 30) +
    `<path d="${ellipse(cx, rim, s.rx, ry)}" fill="${tint(c, 18)}"/>` + stroke(ellipse(cx, rim, s.rx, ry), c, 22);
}

export const chef: Scene = {
  id: "chef", crumb: "SYNTH / 1/1 CHEF", label: "Four pans on the stove, sizzling with the sound",
  create() {
    // Frame the stove: every pan, its handle, its burner and its steam.
    let left = Infinity, right = -Infinity, top = Infinity, bottom = -Infinity;
    for (const [x, y, z] of [[STOVE.x, STOVE.y + STOVE.d, -STOVE.h], [STOVE.x + STOVE.w, STOVE.y, -STOVE.h], [STOVE.x + STOVE.w, STOVE.y + STOVE.d, -STOVE.h]]) {
      const [sx, sy] = at(x, y, z);
      left = Math.min(left, sx); right = Math.max(right, sx); bottom = Math.max(bottom, sy);
    }
    for (let b = 0; b < 4; b++) {
      const { s, cx, base, ry, rim } = placeOf(b);
      left = Math.min(left, cx - s.rx - 7); right = Math.max(right, cx + s.rx + s.handle + 2);
      top = Math.min(top, rim - ry - RISE - 2); bottom = Math.max(bottom, base + 8);
    }
    const k = Math.min(304 / (right - left), 128 / (bottom - top));
    const frame = `translate(${f(160 - ((left + right) / 2) * k)} ${f(68 - ((top + bottom) / 2) * k)}) scale(${f(k)})`;
    const pans = [0, 1, 2, 3].map(pan);
    const slab = box(STOVE.x, STOVE.y, -STOVE.h, STOVE.w, STOVE.d, STOVE.h, GREY, 40, 0, 0);
    const stove = slab.faces.map((q) => `<path d="${q.d}" fill="${q.fill}"/>`).join("") +
      `<path d="${slab.lines}" fill="none" stroke="${tint(GREY, 160)}" stroke-width="${f(1 / k)}" stroke-linejoin="round"/>`;
    const burners = [0, 1, 2, 3].map((b) => stroke(ellipse(b * P, (b * P) / 2 + 1, 13, 6.5), FADED[b], 22));
    const heard = [0, 0, 0, 0], sizzle = [0, 0, 0, 0];
    return {
      render(env) {
        let out = `<g transform="${frame}">` + stove;
        for (let b = 0; b < 4; b++) {
          // follow(): the level smoothed over 0.2 s; its octaves against the knee, five and a half of them, as heat.
          heard[b] += (env.level - heard[b]) * (1 - Math.exp(-env.dt / 0.2));
          let heat = 0;
          if (heard[b] > 1e-4 && DRIVE[b] > 0) {
            const x = Math.max(0, Math.min(256, (Math.log2(heard[b] / 0.75) + UNDER[b] + 5) * 47));
            heat = Math.min(256, Math.trunc(((Math.pow(2, (2 * x) / 256) * 256 - 256) * 85) / 256));
          }
          sizzle[b] = (sizzle[b] + heat * 640 * env.dt) % 4294967296;
          const phase = Math.floor(sizzle[b]) >>> 0;
          const { s, cx, base, ry, rim } = placeOf(b), c = TINT[b];

          // The burner, and its flames as tall as the drive, flickering only while it sizzles.
          out += burners[b];
          const drive = DRIVE[b];
          if (drive >= 300) {
            let d = "";
            for (let j = -2; j <= 2; j++) {
              const ph = (Math.imul(phase, 5 + j) >>> 0) >>> 3;
              const wobble = (((ph >>> 8) & 255) - 128) * heat / 8192;
              const tall = j === 0 ? 4 : j === -2 || j === 2 ? 2 : 3;
              const h = ((3 + (drive * 7) / 32768) * tall) / 4 + wobble / 8;
              const x = cx + j * 5, w = 2, y = base + (Math.abs(j) === 2 ? -1 : 0);
              d += `M${f(x - w)} ${f(y)}C${f(x - w)} ${f(y - h / 2)} ${f(x - w / 4)} ${f(y - (h * 3) / 4)} ${f(x)} ${f(y - h)}` +
                `C${f(x + w / 4)} ${f(y - (h * 3) / 4)} ${f(x + w)} ${f(y - h / 2)} ${f(x + w)} ${f(y)}`;
            }
            out += stroke(d, c, 18, drive < 3000 ? ((drive - 300) * 256) / 2700 : 256);
          }
          out += pans[b];

          // The sizzle: bubbles (sparks on the griddle), each its own life, and up to three wisps of steam.
          if (heat < 4) continue;
          const rx = s.rx - 5, sry = ry - 2;
          let d = "";
          for (let j = 0; j < 8 && j * 256 + 64 < 8 * heat; j++) {
            const t = (phase * 2 + j * 0x2000) >>> 0, life = t & 0xffff, n = t >>> 16;
            const h = hash(j + b * 8, n);
            const u = (h & 255) - 128, v = ((h >>> 8) & 255) - 128;
            const x = cx + (u * rx) / 128, y = rim + (v * sry) / 160;
            if (s.square) {
              const dir = (h >>> 16) & 1 ? 1 : -1, up = Math.trunc((life * 18) / 65536), across = dir * Math.trunc((life * 8) / 65536);
              const len = 2 + (heat * 3) / 256;
              d += `M${f(x + across)} ${f(y - up)}L${f(x + across + (dir * len) / 3)} ${f(y - up - len)}`;
            } else {
              const r = 1 + (life * (1 + (heat * 2) / 256)) / 65536;
              d += ellipse(x, y - r, r, r);
            }
          }
          if (d) out += stroke(d, c, 18, 128 + heat / 2);
          for (let j = 0; j < 3 && j * 256 + 32 < 3 * heat; j++) {
            const part = Math.min(256, 3 * heat - j * 256);
            const life = (phase + j * 0x5555) & 0xffff;
            const h = (RISE * 2) / 3, w = 3;
            const y0 = rim - ry - ((RISE - h) * life) / 65536;
            const x = cx + ((j - 1) * rx * 3) / 4;
            const alpha = ((((65536 - life) >> 8) * part) >> 8) * (150 + heat / 2) / 256;
            if (alpha < 12) continue;
            out += stroke(`M${f(x)} ${f(y0)}C${f(x - w)} ${f(y0 - h / 6)} ${f(x - w)} ${f(y0 - h / 3)} ${f(x)} ${f(y0 - h / 2)}` +
              `C${f(x + w)} ${f(y0 - (h * 2) / 3)} ${f(x + w)} ${f(y0 - (h * 5) / 6)} ${f(x)} ${f(y0 - h)}`, c, 18, alpha);
          }
        }
        return out + "</g>";
      },
    };
  },
};
