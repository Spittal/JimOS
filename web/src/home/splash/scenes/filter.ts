// The filter (modules/filter/filter.c's visual, ported): its response over log frequency, 20 Hz to 20 kHz, +24 dB to
// -36 dB, at the golden's settings (low-pass, cutoff 185 Hz, resonance 87, envelope 70): the analogue prototype's
// |H| that response_db computes, with extra points about the cutoff. The flat picture is stood on the floor in the
// unit's projection, the response a wall in the cutoff's blue. What follows the sound: the envelope follower
// (rising in 1.5 ms, falling in 190 ms) opens the cutoff; the response at the control's cutoff stays behind, faded,
// with an orange line on the floor from there to where the sound has taken it; the level thickens the curve; the
// green ring marks the resonant peak.
import { f, hex, tint, type RGB } from "@/art/jim";
import type { Scene } from "@/home/splash/scene";

const BLUE: RGB = [0x5b, 0x8d, 0xff], BLUE_FADED: RGB = [0x22, 0x35, 0x60], GREEN: RGB = [0x1f, 0xe3, 0x9a], ORANGE: RGB = [0xff, 0xa6, 0x00];
const VIEW_LOW = 3966, VIEW_HIGH = 34580, DB_TOP = 24, DB_BOTTOM = -36; // pitch in 1/256 semitone
const CUTOFF = 13827;                                  // 185 Hz
const RESONANCE = 0.87, K = 2 * Math.pow(50, -RESONANCE); // k = 1/Q = 2 x 50^-resonance
const AMOUNT = 0.7, ENV_SPAN = 60 * 256;               // the envelope: 5 octaves at full scale and amount
const NEAR = [-1536, -384, -96, -24, 0, 24, 96, 384, 1536];

/** response_db for the low-pass: dB `r` octaves from the cutoff. */
function responseDb(r: number) {
  const v = Math.pow(2, -Math.abs(r)), u = v * v;
  const num = r > 0 ? u * u : 1, den = (1 - u) * (1 - u) + K * K * u;
  return 10 * Math.log10(num / den);
}

// The picture in plane pixels: along x the frequency, z the level (the floor at the bottom, -40 dB), D thick.
const L = 200, D = 10, ZDB = 1.2, FLOOR = 12, BACK = 8;
const zOf = (db: number) => (Math.max(DB_BOTTOM - 4, Math.min(DB_TOP, db)) - (DB_BOTTOM - 4)) * ZDB;
const xOf = (pitch: number) => ((pitch - VIEW_LOW) * L) / (VIEW_HIGH - VIEW_LOW);

function view() {
  const pts: Array<[number, number, number]> = [[-4, -BACK - 4, 0], [L + 4, -BACK - 4, 0], [-4, D + FLOOR, 0], [L + 4, D + FLOOR, 0], [0, 0, zOf(DB_TOP) + 6], [xOf(CUTOFF + 14 * 256), 0, zOf(DB_TOP) + 6]];
  const sx = pts.map(([x, y]) => x - y), sy = pts.map(([x, y, z]) => (x + y) / 2 - z);
  const w = Math.max(...sx) - Math.min(...sx), h = Math.max(...sy) - Math.min(...sy);
  const k = Math.min(304 / w, 126 / h);
  const ox = 160 - ((Math.max(...sx) + Math.min(...sx)) / 2) * k, oy = 68 - ((Math.max(...sy) + Math.min(...sy)) / 2) * k;
  return { k, xy: (x: number, y: number, z: number): [number, number] => [ox + (x - y) * k, oy + ((x + y) / 2 - z) * k] };
}

/** curve(): the points from 20 Hz to 20 kHz, a quarter of the module's pixels apart, and the extra ones about the cutoff. */
function points(cutoff: number) {
  const out: Array<[number, number]> = [];
  const n = 76;
  let k = 0;
  for (let i = 0; i <= n; i++) {
    const grid = VIEW_LOW + ((VIEW_HIGH - VIEW_LOW) * i) / n;
    while (k < NEAR.length && cutoff + NEAR[k] <= grid) {
      const pitch = cutoff + NEAR[k++];
      if (pitch >= VIEW_LOW) out.push([xOf(pitch), zOf(responseDb((pitch - cutoff) / 256 / 12))]);
    }
    out.push([xOf(grid), zOf(responseDb((grid - cutoff) / 256 / 12))]);
  }
  return out;
}

export const filter: Scene = {
  id: "filter", crumb: "SYNTH / 1/1 FILTER", label: "A filter's response, opening with the sound",
  create() {
    const { k, xy } = view();
    const p = (x: number, y: number, z: number) => xy(x, y, z).map(f).join(" ");
    const px = (w: number) => f((w / 16) * (1 + k) / 2);
    const floor = `<path d="M${p(-4, -BACK - 4, 0)}L${p(L + 4, -BACK - 4, 0)}L${p(L + 4, D + FLOOR, 0)}L${p(-4, D + FLOOR, 0)}Z" fill="#0b0b0b" stroke="#212021" stroke-width="1"/>`;
    const zero = `<path d="M${p(0, -BACK, zOf(0))}L${p(L, -BACK, zOf(0))}" stroke="#3a393a" stroke-width="${px(16)}"/>`;
    let env = 0, shown = 0; // the follower and the picture's level (0.2 s)
    return {
      render(e) {
        const dt = e.dt;
        env += (e.level - env) * (1 - Math.exp(-dt / (e.level > env ? 0.0015 : 0.19)));
        shown += (e.level - shown) * (1 - Math.exp(-dt / 0.2));
        const now = CUTOFF + env * AMOUNT * ENV_SPAN * 0.45; // the follower at the phrase's level: about a third of full scale
        const pushed = now - CUTOFF > 64;
        let out = floor + zero;
        // The control's response, faded, behind.
        if (pushed) {
          out += `<path d="${points(CUTOFF).map(([x, z], i) => (i ? "L" : "M") + p(x, -BACK, z)).join("")}" fill="none" stroke="${hex(BLUE_FADED)}" stroke-width="${px(18)}" stroke-linejoin="bevel"/>`;
        }
        // The wall: each column's top and front, far to near.
        const pts = points(now);
        const glow = 96 + 40 * shown, top = tint(BLUE, glow), front = tint(BLUE, (glow * 5) / 8);
        for (let i = 0; i + 1 < pts.length; i++) {
          const [a, za] = pts[i], [b, zb] = pts[i + 1];
          if (b - a < 1e-3) continue;
          out += `<path d="M${p(a, 0, za)}L${p(b, 0, zb)}L${p(b, D, zb)}L${p(a, D, za)}Z" fill="${top}" stroke="${top}" stroke-width="0.4"/>` +
            `<path d="M${p(a, D, za)}L${p(b, D, zb)}L${p(b, D, 0)}L${p(a, D, 0)}Z" fill="${front}" stroke="${front}" stroke-width="0.4"/>`;
        }
        const [ex, ez] = pts[pts.length - 1];
        out += `<path d="M${p(ex, 0, ez)}L${p(ex, D, ez)}L${p(ex, D, 0)}L${p(ex, 0, 0)}Z" fill="${tint(BLUE, (glow * 3) / 8)}"/>`;
        // The curve along the wall's top, thicker as it is louder: 1.4 px at -48 dB and below, 2 px at full scale.
        const db = Math.max(-48, 20 * Math.log10(Math.max(1e-6, shown)));
        const width = 22 + ((db + 48) * 10) / 48;
        out += `<path d="${pts.map(([x, z], i) => (i ? "L" : "M") + p(x, D, z)).join("")}" fill="none" stroke="${hex(BLUE)}" stroke-width="${px(width)}" stroke-linejoin="bevel"/>` +
          `<path d="${pts.map(([x, z], i) => (i ? "L" : "M") + p(x, 0, z)).join("")}" fill="none" stroke="${hex(BLUE)}" stroke-opacity="0.5" stroke-width="${px(16)}" stroke-linejoin="bevel"/>`;
        // The envelope's push, on the floor before the wall.
        if (pushed) {
          out += `<path d="M${p(xOf(CUTOFF), D + FLOOR - 4, 0)}L${p(xOf(now), D + FLOOR - 4, 0)}" stroke="${hex(ORANGE)}" stroke-width="${px(30)}" stroke-linecap="round"/>`;
        }
        // The resonance's peak: a green ring standing in the wall's face, at the cutoff.
        const r = 3 + RESONANCE * 2, zp = zOf(Math.min(DB_TOP, responseDb(0))), xp = xOf(now);
        let ring = "";
        for (let i = 0; i <= 24; i++) {
          const a = (2 * Math.PI * i) / 24;
          ring += (i ? "L" : "M") + p(xp + r * Math.cos(a), D, zp + r * Math.sin(a));
        }
        out += `<path d="${ring}Z" fill="none" stroke="${hex(GREEN)}" stroke-opacity="${f((64 + RESONANCE * 192) / 256)}" stroke-width="${px(22)}"/>`;
        return out;
      },
    };
  },
};
