// Drumsampler (modules/drumsampler/drumsampler.c, visual() and key_grid(), with the UI kit's blocks): the kit page laid
// on the floor. A one-second loop of eight hits, cut at its hits (key k plays slice k mod 8): the waveform, the part of
// the key played last bright, its in point green and its out white; the playhead yellow across the part while it
// plays to its end; under it the 24 keys, raised, the key played last yellow, the sounding ones lit and popping up.
// The blocks show that key's pitch, in, out and play mode. Each hit makes its key the one shown, as on the unit.
import type { Scene } from "@/home/splash/scene";
import {
  BLOCKS_Y0, BLOCKS_Y1, DARK, ENC, WHITE, YELLOW, block, blockRow, css, fill, glass, latest, slab, stage,
} from "@/home/splash/page";

const X0 = 6, W = 305;
const KH = 6, KY = 64 - 1 - (2 * KH + 2), TOP = 6 + 5, HEIGHT = KY - 6 - TOP, MID = TOP + Math.trunc(HEIGHT / 2);
const HITS = 8, SLICE = 1 / HITS; // seconds a slice: the loop is 1.00 s
const BASE = 1.2, POP = 4;

// The loop's eight hits (a kick, hats, a snare): how loud, how fast each falls away.
const SOUNDS: Array<[number, number]> = [[0.95, 9], [0.32, 40], [0.75, 16], [0.3, 40], [0.9, 10], [0.7, 12], [0.36, 34], [0.72, 15]];
// The waveform, a column a pixel, as idle() works it out: each column's peak up and down, 0..255.
const COLUMNS = (() => {
  let seed = 0x2545f491;
  const rand = () => ((seed = (seed * 1103515245 + 12345) >>> 0) >>> 8) / 16777216;
  return Array.from({ length: W }, (_, x) => {
    const t = x / W, i = Math.floor(t / SLICE), u = t - i * SLICE, [amp, fall] = SOUNDS[i];
    const a = Math.min(1, u * 400) * amp * Math.exp(-u * fall) + 0.015;
    return [Math.round(255 * a * (0.55 + 0.45 * rand())), Math.round(255 * a * (0.55 + 0.45 * rand()))];
  });
})();
const half = Math.trunc(HEIGHT / 2);
/** waveform(): the columns between a and b (pixels from X0) as one path. */
const columns = (a: number, b: number) => {
  let d = "";
  for (let x = a; x < b; x++) {
    const [hi, lo] = COLUMNS[x];
    const y0 = MID - Math.trunc((hi * half) / 255), y1 = MID + Math.trunc((lo * half) / 255) + 1;
    d += `M${X0 + x} ${y0}h1V${y1}h-1Z`;
  }
  return d;
};
/** seconds(): "0.25 s", from frames. */
const seconds = (s: number) => {
  const c = Math.floor(Math.round(s * 44100) / 441);
  return `${Math.trunc(c / 100)}.${String(c % 100).padStart(2, "0")} s`;
};
const sliceOf = (key: number) => key % HITS;
const xOf = (s: number) => X0 + Math.trunc(s * W); // frame_x over the whole loop

export const drumsampler: Scene = {
  id: "drumsampler", crumb: "DRUM / DRUMSAMPLER", label: "The drum sampler's loop, cut at its hits, its slices playing",
  records: true, drums: true,
  create() {
    const s = stage(6, 6, 311, 126, BASE + POP + 3);
    const base = s.open + glass(s, 0, 4, 317, 130);
    // Each slice's waveform and the blocks of a key that plays it, made the first time they are shown.
    const waves = new Map<number, string>(), rows = new Map<number, string>();
    const waveOf = (slice: number) => {
      let w = waves.get(slice);
      if (!w) {
        const sx = xOf(slice * SLICE), ex = xOf((slice + 1) * SLICE);
        w = `<path d="${columns(0, sx - X0) + columns(ex - X0, W)}" fill="${css(DARK)}"/>` +
          `<path d="${columns(sx - X0, ex - X0)}" fill="${css(WHITE)}"/>` +
          fill(sx, TOP - 3, sx + 1, TOP + HEIGHT + 3, ENC[1]) + fill(ex - 1, TOP - 3, ex, TOP + HEIGHT + 3, ENC[2]);
        waves.set(slice, w);
      }
      return w;
    };
    const rowOf = (key: number) => {
      let r = rows.get(key);
      if (!r) {
        const sl = sliceOf(key), a = sl * SLICE, b = (sl + 1) * SLICE;
        r = blockRow(s, 2, (e, x0, x1) => {
          const y0 = BLOCKS_Y0, y1 = BLOCKS_Y1;
          if (e === 0) return block(x0, y0, x1, y1, 0, "pitch", "0 st", { kind: "none" });
          if (e === 1) return block(x0, y0, x1, y1, 1, "in", seconds(a), { kind: "bar", at: Math.trunc(a * 1000), of: 1000 });
          if (e === 2) return block(x0, y0, x1, y1, 2, "out", seconds(b), { kind: "bar", at: Math.trunc(b * 1000), of: 1000 });
          return block(x0, y0, x1, y1, 3, "play mode", "to end", { kind: "none" });
        });
        rows.set(key, r);
      }
      return r;
    };
    return {
      render(env) {
        const last = latest(env.notes, env.t);
        const current = last ? last.pitch % 24 : 0;
        const since = new Array<number>(24).fill(Infinity);
        for (const n of env.notes) if (n.at <= env.t) since[n.pitch % 24] = env.t - n.at;
        let out = base + `<g transform="${s.flat(0)}">${waveOf(sliceOf(current))}`;
        // The playheads: a voice plays its slice to its end, at the loop's own speed (pitch 0).
        for (let k = 0; k < 24; k++) {
          const u = since[k];
          if (u < SLICE) {
            const px = xOf(sliceOf(k) * SLICE + u);
            out += fill(px, TOP, px + 1, TOP + HEIGHT, YELLOW);
          }
        }
        out += "</g>";
        for (let k = 0; k < 24; k++) {
          const kx = X0 + (k % 12) * 25, ky = KY + Math.floor(k / 12) * (KH + 2), u = since[k];
          const colour = k === current ? YELLOW : u < SLICE ? WHITE : DARK;
          out += slab(s, kx + 1, ky, kx + 24, ky + KH, 0, BASE + (u < 1 ? POP * Math.exp(-u * 9) : 0), colour);
        }
        return out + rowOf(current) + "</g>";
      },
    };
  },
};
