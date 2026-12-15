// Drumsynth (modules/drumsynth/drumsynth.c, visual(), and the UI kit's blocks, core/ui/src/ui.c): the kit page laid on
// the floor. The 24 keys in two rows of twelve, raised a little: the key played last yellow, the sounding ones lit and
// popping up as they are hit; its name under them, big; the four blocks with that key's pitch, decay, sweep and noise,
// at the default kit. Each hit makes its key the one shown, as on the unit; a key sounds for 1.5 times its decay.
import type { Scene } from "@/home/splash/scene";
import { BLOCKS_Y0, BLOCKS_Y1, DARK, WHITE, YELLOW, block, blockRow, glass, latest, slab, stage, text } from "@/home/splash/page";

// ---- The drumsynth's own. ----

const NAMES = [
  "kick", "kick 2", "snare", "snare 2", "rim", "clap", "hat", "open hat", "low tom", "mid tom", "high tom",
  "cowbell", "clave", "shaker", "crash", "ride", "zap", "laser", "boom", "blip", "burst", "metal", "tick", "thump",
];
// The default kit's pitch, decay, sweep and noise (drumsynth.c, default_kit).
const KIT = [
  [2867, 23542, 20479, 1638], [4098, 19907, 24575, 2621], [11883, 19116, 6553, 21299], [13173, 16321, 4096, 24575],
  [19648, 8573, 2458, 9830], [22387, 20149, 0, 31129], [30517, 11081, 0, 32112], [30517, 25321, 0, 32112],
  [6837, 24194, 8192, 3277], [9320, 23115, 8192, 3277], [11883, 22162, 8192, 3277], [19182, 21034, 0, 0],
  [28423, 9953, 0, 0], [32460, 13589, 0, 32767], [32460, 32115, 0, 32767], [31558, 30561, 0, 22937],
  [16910, 21034, 32767, 0], [24329, 18527, 24575, 3277], [1360, 30988, 8192, 0], [25836, 6794, 8192, 0],
  [23098, 22814, 0, 32767], [21591, 25321, 1638, 9830], [32460, 2508, 0, 16384], [5139, 15368, 12288, 6553],
];
const decayMs = (v: number) => Math.round(2 ** ((479850 + ((v * 31309) >> 11)) / 65536) / 16);
/** control_text: "50 hz", "3.5 khz", "450 ms", "2.5 oct", "5%". */
function controlText(c: number, v: number) {
  if (c === 0) {
    const hz = Math.round(440 * 2 ** ((24 + (v * 168) / 65536 - 69) / 12));
    const t = Math.floor((hz + 50) / 100);
    return hz < 1000 ? `${hz} hz` : `${Math.trunc(t / 10)}.${t % 10} khz`;
  }
  if (c === 1) return `${decayMs(v)} ms`;
  if (c === 2) { const t = (v * 40 + 16384) >> 15; return `${Math.trunc(t / 10)}.${t % 10} oct`; }
  return `${Math.trunc((v * 100 + 16383) / 32767)}%`;
}
const LABELS = ["pitch", "decay", "sweep", "noise"];
// Each key's four blocks, worked out once.
const BLOCKS = KIT.map((k) => (e: number, x0: number, x1: number) =>
  block(x0, BLOCKS_Y0, x1, BLOCKS_Y1, e, LABELS[e], controlText(e, k[e]), { kind: "bar", at: Math.trunc((k[e] * 1000) / 32767), of: 1000 }));

const KEY_W = 25, KEY_H = 12, TOP = 10, BASE = 1.5, POP = 5;

export const drumsynth: Scene = {
  id: "drumsynth", crumb: "DRUM / DRUMSYNTH", label: "The drum synth's kit, its keys lighting as they are hit",
  records: true, drums: true,
  create() {
    const s = stage(6, 6, 311, 126, BASE + POP + 4);
    const base = s.open + glass(s, 0, 4, 317, 130);
    // The blocks for each key, built the first time it is shown.
    const rows = new Map<number, string>();
    const rowOf = (key: number) => {
      let r = rows.get(key);
      if (!r) rows.set(key, (r = blockRow(s, 2, BLOCKS[key])));
      return r;
    };
    return {
      render(env) {
        const last = latest(env.notes, env.t);
        const current = last ? last.pitch % 24 : 0;
        // Each key's latest hit: lit while its voice sounds (1.5 times its decay).
        const since = new Array<number>(24).fill(Infinity);
        for (const n of env.notes) if (n.at <= env.t) since[n.pitch % 24] = env.t - n.at;
        let out = base;
        // The name, big, on the glass under the keys.
        const name = `${current + 1} ${NAMES[current]}`;
        out += `<g transform="${s.flat(0)}">${text(7, 48, 2, name, WHITE)}</g>`;
        // The keys, far to near: the far row first, each row left to right.
        for (let k = 0; k < 24; k++) {
          const kx = 6 + (k % 12) * KEY_W, ky = TOP + Math.floor(k / 12) * (KEY_H + 3);
          const u = since[k], sounding = u < (1.5 * decayMs(KIT[k][1])) / 1000;
          const colour = k === current ? YELLOW : sounding ? WHITE : DARK;
          const h = BASE + (u < 1 ? POP * Math.exp(-u * 9) : 0);
          out += slab(s, kx + 1, ky, kx + KEY_W - 1, ky + KEY_H, 0, h, colour);
        }
        return out + rowOf(current) + "</g>";
      },
    };
  },
};
