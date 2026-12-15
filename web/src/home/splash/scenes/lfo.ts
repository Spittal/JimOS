// The LFO (modules/lfo/lfo.c's visual, ported): the wave scrolling right to left past a red line, at the module's
// initial settings (a sine, free at 0.9 Hz, depth +50%): two cycles in the window, sixteen corners a cycle, the shape
// at full depth faded behind the one heard. The flat window is stood on the floor in the unit's projection, each
// wave a ribbon through it; the red line is a pane across it, the dot where the heard wave crosses. It runs free,
// as the module's does: its speed, not the sound, moves it.
import { f, hex, tint, type RGB } from "@/art/jim";
import type { Scene } from "@/home/splash/scene";

const BLUE: RGB = [0x5b, 0x8d, 0xff], BLUE_FADED: RGB = [0x22, 0x35, 0x60], RED: RGB = [0xff, 0x3c, 0x3c];
const LINE = "#212021";
const HZ = 0.9, DEPTH = 0.5, CORNERS = 16, CYCLES = 2; // millihertz(16000's increment); the window: 512 / 256

// The window in plane pixels: along x the time, z the value about the middle, D the ribbons' width.
const L = 200, D = 12, MID = 26, A = 22, FLOOR = 10;

function view() {
  const pts: Array<[number, number, number]> = [[-4, -4, 0], [L + 4, -4, 0], [-4, D + FLOOR, 0], [L + 4, D + FLOOR, 0], [0, 0, MID + A + 6], [L, 0, MID + A + 6]];
  const sx = pts.map(([x, y]) => x - y), sy = pts.map(([x, y, z]) => (x + y) / 2 - z);
  const w = Math.max(...sx) - Math.min(...sx), h = Math.max(...sy) - Math.min(...sy);
  const k = Math.min(304 / w, 126 / h);
  const ox = 160 - ((Math.max(...sx) + Math.min(...sx)) / 2) * k, oy = 68 - ((Math.max(...sy) + Math.min(...sy)) / 2) * k;
  return { k, p: (x: number, y: number, z: number) => `${f(ox + (x - y) * k)} ${f(oy + ((x + y) / 2 - z) * k)}` };
}

export const lfo: Scene = {
  id: "lfo", crumb: "SYNTH / 1/1 LFO", label: "An LFO's wave scrolling past the moment now",
  create() {
    const { k, p } = view();
    const px = (w: number) => f((w / 16) * (1 + k) / 2);
    const per = L / CYCLES, mid = L / 2, top = MID + A + 6;
    const floor = `<path d="M${p(-4, -4, 0)}L${p(L + 4, -4, 0)}L${p(L + 4, D + FLOOR, 0)}L${p(-4, D + FLOOR, 0)}Z" fill="#0b0b0b" stroke="${LINE}" stroke-width="1"/>`;
    // "none": the middle, faint, across the window at the ribbons' height.
    const none = `<path d="M${p(0, D / 2, MID)}L${p(L, D / 2, MID)}" stroke="#3a393a" stroke-width="${px(16)}"/>`;
    const pane = (y: number) => `M${p(mid, y, 0)}L${p(mid, y, top)}`;
    const paneFill = `<path d="M${p(mid, 0, 0)}L${p(mid, 0, top)}L${p(mid, D + FLOOR, top)}L${p(mid, D + FLOOR, 0)}Z" fill="${hex(RED)}" fill-opacity="0.1"/>`;
    const paneBack = `<path d="${pane(0)}" stroke="${hex(RED)}" stroke-opacity="0.55" stroke-width="${px(32)}"/>`;
    const paneFront = `<path d="${pane(D + FLOOR)}M${p(mid, 0, 0)}L${p(mid, D + FLOOR, 0)}" stroke="${hex(RED)}" stroke-width="${px(32)}"/>`;

    /** The wave's corners in the window, clipped to it (trace_to), as plane (x, z). */
    const trace = (now: number, depth: number) => {
      const pts: Array<[number, number]> = [];
      let prev: [number, number] | null = null;
      for (let n = -2; n <= 2; n++) {
        for (let i = 0; i <= CORNERS; i++) {
          const x = mid + (n + i / CORNERS - now) * per, z = MID + Math.sin((2 * Math.PI * i) / CORNERS) * depth * A;
          if (prev && !(x < 0 || prev[0] > L)) {
            let [ax, az] = prev, bx = x, bz = z;
            if (ax < 0) { az += ((bz - az) * (0 - ax)) / (bx - ax); ax = 0; }
            if (bx > L) { bz = az + ((bz - az) * (L - ax)) / (bx - ax); bx = L; }
            if (!pts.length) pts.push([ax, az]);
            pts.push([bx, bz]);
          }
          prev = [x, z];
        }
      }
      return pts;
    };
    /** A ribbon: the wave across the window's width, its near edge in the colour. */
    const ribbon = (pts: Array<[number, number]>, colour: RGB, glow: number, width: number) => {
      let faces = "", near = "", far = "";
      for (let i = 0; i + 1 < pts.length; i++) {
        const [a, za] = pts[i], [b, zb] = pts[i + 1];
        faces += `M${p(a, 0, za)}L${p(b, 0, zb)}L${p(b, D, zb)}L${p(a, D, za)}Z`;
      }
      pts.forEach(([x, z], i) => { near += (i ? "L" : "M") + p(x, D, z); far += (i ? "L" : "M") + p(x, 0, z); });
      const fill = tint(colour, glow);
      return `<path d="${faces}" fill="${fill}" stroke="${fill}" stroke-width="0.4" stroke-linejoin="bevel"/>` +
        `<path d="${far}" fill="none" stroke="${hex(colour)}" stroke-opacity="0.5" stroke-width="${px(width * 0.75)}" stroke-linejoin="bevel"/>` +
        `<path d="${near}" fill="none" stroke="${hex(colour)}" stroke-width="${px(width)}" stroke-linejoin="bevel"/>`;
    };
    return {
      render(env) {
        const now = (env.t * HZ) % 1; // cycles, wrapped: the window shows the same two either way
        const v = Math.sin(2 * Math.PI * now) * DEPTH;
        let out = floor + paneBack + none;
        out += ribbon(trace(now, 1), BLUE_FADED, 70, 18);
        out += ribbon(trace(now, DEPTH), BLUE, 96, 24);
        out += paneFill + paneFront;
        // Now: where the heard wave crosses the red line.
        const [cx, cy] = p(mid, D / 2, MID + v * A).split(" ").map(Number);
        out += `<path d="M${p(mid, D / 2, 0)}L${p(mid, D / 2, MID + v * A)}" stroke="${hex(RED)}" stroke-width="${px(16)}" stroke-dasharray="1.5 1.5"/>` +
          `<circle cx="${cx}" cy="${cy}" r="${f(3 * k)}" fill="${hex(RED)}"/>`;
        return out;
      },
    };
  },
};
