// The drum envelope (modules/drumstyle/drumstyle.c's draw_curve, ported): the level over a hit as jim/dsp/drum_env.h
// gives it, at the golden's settings (attack 20%, middle 75%, release 10%, region 20-53%): the rise in blue, the
// plateau in green between the region's two orange edges, the fall in white, a dot at each end. The flat curve is
// stood up on the floor as a wall in the unit's projection, its top the curve. Each hit traces it: the wall lights
// from the hit's start to where the hit is now, and fades behind.
import { f, hex, tint, type RGB } from "@/art/jim";
import type { Note, Scene } from "@/home/splash/scene";

const rgb = (h: string): RGB => [parseInt(h.slice(1, 3), 16), parseInt(h.slice(3, 5), 16), parseInt(h.slice(5, 7), 16)];
// jim_ui_encoder_colour: blue, green, white, orange.
const BLUE = rgb("#2878ff"), GREEN = rgb("#28dc5a"), WHITE = rgb("#e6e6e6"), ORANGE = rgb("#ffa600");
const LINE = "#212021"; // JIM_UI_LINE

// The settings (Q15 as fractions) and the shape drum_env.h makes of them.
const ATTACK = 0.2, MIDDLE = 0.75, RELEASE = 0.1, REGION = 0.3;
const P0 = (REGION * 43691) / 65536, P1 = P0 + 21845 / 65536;
const curve = (u: number) => (1 - u) * (1 - u);
const levelAt = (x: number) =>
  x < P0 ? MIDDLE + (ATTACK - MIDDLE) * curve(x / P0) : x < P1 ? MIDDLE : RELEASE + (MIDDLE - RELEASE) * curve((x - P1) / (1 - P1));

// The wall, in plane pixels: along x the hit, z the level, D thick.
const L = 176, D = 18, Z = 44, N = 132, FLOOR = 8;
const HITS: Note[] = Array.from({ length: 6 }, (_, k) => ({ at: 0.35 + k * 0.8, len: 0.62, pitch: 0 }));

/** The projection about the art's middle, scaled to fill it. */
function view() {
  const pts: Array<[number, number, number]> = [[-4, -4, 0], [L + 4, -4, 0], [-4, D + FLOOR, 0], [L + 4, D + FLOOR, 0]];
  for (let i = 0; i <= 20; i++) pts.push([(i / 20) * L, 0, levelAt(i / 20) * Z + 4]);
  const sx = pts.map(([x, y]) => x - y), sy = pts.map(([x, y, z]) => (x + y) / 2 - z);
  const w = Math.max(...sx) - Math.min(...sx), h = Math.max(...sy) - Math.min(...sy);
  const k = Math.min(304 / w, 124 / h);
  const ox = 160 - ((Math.max(...sx) + Math.min(...sx)) / 2) * k, oy = 68 - ((Math.max(...sy) + Math.min(...sy)) / 2) * k;
  return { k, p: (x: number, y: number, z: number) => `${f(ox + (x - y) * k)} ${f(oy + ((x + y) / 2 - z) * k)}` };
}

export const envelope: Scene = {
  id: "envelope", crumb: "DRUM / ENVELOPE", label: "A drum hit's envelope, traced with each hit", drums: true, notes: HITS,
  create() {
    const { k, p } = view();
    const px = (w: number) => f((w / 16) * (1 + k) / 2); // the module's widths, widened half as the picture is
    const xs = Array.from({ length: N + 1 }, (_, i) => (i / N) * L);
    const zs = xs.map((_, i) => levelAt(i / N) * Z);
    const colourOf = (i: number) => ((i + 0.5) / N < P0 ? BLUE : (i + 0.5) / N < P1 ? GREEN : WHITE);
    // Each column's top and front, far to near (the camera is at +x, +y).
    const tops = xs.slice(0, N).map((x, i) =>
      `M${p(x, 0, zs[i])}L${p(xs[i + 1], 0, zs[i + 1])}L${p(xs[i + 1], D, zs[i + 1])}L${p(x, D, zs[i])}Z`);
    const fronts = xs.slice(0, N).map((x, i) =>
      `M${p(x, D, zs[i])}L${p(xs[i + 1], D, zs[i + 1])}L${p(xs[i + 1], D, 0)}L${p(x, D, 0)}Z`);
    const end = `M${p(L, 0, zs[N])}L${p(L, D, zs[N])}L${p(L, D, 0)}L${p(L, 0, 0)}Z`;
    // The floor and its line (the module's rule under the curve), then the region's edges, plateau to the floor.
    const floor = `<path d="M${p(-4, -4, 0)}L${p(L + 4, -4, 0)}L${p(L + 4, D + FLOOR, 0)}L${p(-4, D + FLOOR, 0)}Z" fill="#0b0b0b" stroke="${LINE}" stroke-width="1"/>` +
      `<path d="M${p(0, D + FLOOR - 3, 0)}L${p(L, D + FLOOR - 3, 0)}" stroke="#3a393a" stroke-width="${px(16)}"/>`;
    const edges = [P0, P1].map((e) => {
      const x = e * L, z = MIDDLE * Z;
      return `M${p(x, D, z)}L${p(x, D, 0)}L${p(x, D + FLOOR - 3, 0)}M${p(x, 0, z)}L${p(x, D, z)}`;
    }).join("");
    const lip = (from: number, to: number, y: number) => {
      let d = "";
      for (let i = from; i <= to; i++) d += (i === from ? "M" : "L") + p(xs[i], y, zs[i]);
      return d;
    };
    const sections: Array<[number, number, RGB]> = [[0, Math.round(P0 * N), BLUE], [Math.round(P0 * N), Math.round(P1 * N), GREEN], [Math.round(P1 * N), N, WHITE]];
    // A dot as jim_iso_draw_box draws a box: the faces lit from the left, the top outlined.
    const dot = (x: number, z: number, c: RGB) => {
      const t = z + 2.5, bt = z - 2.5, x0 = x - 2.5, x1 = x + 2.5, y0 = D - 2.5, y1 = D + 2.5, g = 200;
      return `<path d="M${p(x0, y1, t)}L${p(x1, y1, t)}L${p(x1, y1, bt)}L${p(x0, y1, bt)}Z" fill="${tint(c, (g * 5) / 8)}"/>` +
        `<path d="M${p(x1, y0, t)}L${p(x1, y1, t)}L${p(x1, y1, bt)}L${p(x1, y0, bt)}Z" fill="${tint(c, (g * 3) / 8)}"/>` +
        `<path d="M${p(x0, y0, t)}L${p(x1, y0, t)}L${p(x1, y1, t)}L${p(x0, y1, t)}Z" fill="${tint(c, g)}" stroke="${hex(c)}" stroke-width="0.8" stroke-linejoin="round"/>`;
    };
    const ends = dot(0, zs[0], P0 > 0 ? BLUE : GREEN) + dot(L, RELEASE * Z, WHITE);
    const lit = new Float32Array(N); // how lit each column is, 0..1
    return {
      render(env) {
        // The hit now, and how far through it: the columns it has passed light up, then fade.
        const hit = [...env.notes].reverse().find((n) => env.t >= n.at);
        const u = hit ? (env.t - hit.at) / hit.len : -1;
        const fade = Math.exp(-env.dt * 3);
        for (let i = 0; i < N; i++) {
          lit[i] *= fade;
          if (u >= 0 && u <= 1.05 && (i + 1) / N <= u) lit[i] = Math.max(lit[i], 1 - Math.min(1, (u - (i + 1) / N) * 1.5));
        }
        let out = floor;
        for (let i = 0; i < N; i++) {
          const c = colourOf(i), g = 120 + 136 * lit[i];
          const top = tint(c, g), front = tint(c, (g * 5) / 8); // each face stroked in its fill: no seams between columns
          out += `<path d="${tops[i]}" fill="${top}" stroke="${top}" stroke-width="0.4"/><path d="${fronts[i]}" fill="${front}" stroke="${front}" stroke-width="0.4"/>`;
        }
        out += `<path d="${end}" fill="${tint(WHITE, 45 + 51 * lit[N - 1])}"/>`;
        out += `<path d="${edges}" fill="none" stroke="${hex(ORANGE)}" stroke-width="${px(16)}"/>`;
        for (const [a, b, c] of sections) {
          out += `<path d="${lip(a, b, 0)}" fill="none" stroke="${hex(c)}" stroke-opacity="0.6" stroke-width="${px(16)}" stroke-linejoin="round"/>` +
            `<path d="${lip(a, b, D)}" fill="none" stroke="${hex(c)}" stroke-width="${px(32)}" stroke-linejoin="round" stroke-linecap="round"/>`;
        }
        out += ends;
        if (u >= 0 && u <= 1) {
          const x = u * L, z = levelAt(u) * Z;
          out += `<path d="M${p(x, 0, z)}L${p(x, D, z)}L${p(x, D, 0)}" fill="none" stroke="#fff" stroke-width="${px(24)}" stroke-linejoin="round"/>`;
        }
        return out;
      },
    };
  },
};
