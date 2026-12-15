// FWFFT (modules/fwfft/fwfft.c's visual, ported): the wet spectrum as stacked lines, newest at the front. Every 58 ms
// the loudest level in each of 28 log-spaced bands becomes a line's heights (51 dB over 0..255, as height_of has
// them), eased into the flat line over three points at each end; the lines move back smoothly between pushes, the
// newest fading in at the front and the oldest out at the back, each hiding those behind it with a solid black fill
// under a white stroke. Here each line is a slice standing on the floor in the unit's projection, the slices
// receding in depth. The spectrum is what is played: a bright tone's harmonics through the module's sine window, as
// loud as it sounds.
import { f } from "@/art/jim";
import type { Note, Scene } from "@/home/splash/scene";

const POINTS = 28, EASE = 3, SHOWN = POINTS + 2 * EASE, VISIBLE = 11, LINES = 16, PUSH = (20 * 128) / 44100;
const BIN_HZ = 44100 / 256;
const BAND_FIRST = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 19, 23, 27, 32, 38, 45, 54, 64, 76, 91, 108, 128];

/** The sine window's transform, |W(d)| for a tone d bins from a bin, 1 at d = 0. */
const kernel = (d: number) => {
  const a = Math.abs(d);
  return Math.abs(a - 0.5) < 1e-6 ? Math.PI / 4 : Math.abs(Math.cos(Math.PI * a) / (1 - 4 * a * a));
};

/** A note's bands at full level, 0..255: each band's loudest bin, each bin the loudest harmonic through the window. */
function spectrum(pitch: number) {
  const f0 = 261.63 * Math.pow(2, pitch / 12);
  const out = new Float32Array(POINTS);
  for (let p = 0; p < POINTS; p++) {
    let most = 1e-9;
    for (let bin = BAND_FIRST[p]; bin < BAND_FIRST[p + 1]; bin++) {
      for (let n = 1; n * f0 < 22050; n++) most = Math.max(most, Math.pow(n, -0.6) * kernel(bin - (n * f0) / BIN_HZ));
    }
    out[p] = Math.max(0, Math.min(255, 240 + 5 * 20 * Math.log10(most)));
  }
  return out;
}

// The picture in plane pixels: along x the line (flat ends, the spectrum in the middle), y the lines' depth, z up.
const FLAT = 40, SPAN = 104, L = 2 * FLAT + SPAN, SP = 8, A = 36;

function view() {
  const pts: Array<[number, number, number]> = [[0, 0, 0], [L, 0, 0], [0, VISIBLE * SP, 0], [L, VISIBLE * SP, 0], [FLAT, 0, A], [FLAT + SPAN, 0, A], [FLAT, VISIBLE * SP, A]];
  const sx = pts.map(([x, y]) => x - y), sy = pts.map(([x, y, z]) => (x + y) / 2 - z);
  const w = Math.max(...sx) - Math.min(...sx), h = Math.max(...sy) - Math.min(...sy);
  const k = Math.min(304 / w, 126 / h);
  const ox = 160 - ((Math.max(...sx) + Math.min(...sx)) / 2) * k, oy = 68 - ((Math.max(...sy) + Math.min(...sy)) / 2) * k;
  return { k, p: (x: number, y: number, z: number) => `${f(ox + (x - y) * k)} ${f(oy + ((x + y) / 2 - z) * k)}` };
}

export const fwfft: Scene = {
  id: "fwfft", crumb: "SYNTH / 1/1 FWFFT", label: "A spectrum as stacked lines, receding as new ones come",
  create() {
    const { k, p } = view();
    const width = f((20 / 16) * (1 + k) / 2);
    const xs = Array.from({ length: SHOWN }, (_, i) => FLAT + (SPAN * (i + 1)) / (SHOWN + 1));
    const shapes = new Map<number, Float32Array>();
    const shapeOf = (n: Note) => shapes.get(n.pitch) ?? shapes.set(n.pitch, spectrum(n.pitch)).get(n.pitch)!;
    const history = Array.from({ length: LINES }, () => new Float32Array(POINTS));
    let newest = 0, pushedAt = 0;
    const smeared = new Float32Array(POINTS);
    return {
      render(env) {
        // A push every 58 ms: the bands as the note sounds now, smeared a little (smear 43: about a push).
        while (env.t - pushedAt >= PUSH) {
          pushedAt += PUSH;
          const note = [...env.notes].reverse().find((n) => env.t >= n.at);
          const db = 20 * Math.log10(Math.max(1e-6, env.level));
          const shape = note ? shapeOf(note) : null;
          newest = (newest + 1) % LINES;
          for (let b = 0; b < POINTS; b++) {
            const v = shape ? Math.max(0, shape[b] + 5 * db) : 0;
            smeared[b] += (v - smeared[b]) * 0.63;
            history[newest][b] = smeared[b];
          }
        }
        const frac = Math.min(1, (env.t - pushedAt) / PUSH);
        let out = "";
        for (let i = VISIBLE; i >= 0; i--) { // back to front
          const alpha = i === 0 ? frac : i === VISIBLE ? 1 - frac : 1;
          if (alpha <= 8 / 256) continue;
          const y = (VISIBLE - i - frac) * SP;
          const line = history[(newest + LINES - i) % LINES];
          const zs = xs.map((_, s) => {
            const band = s < EASE ? 0 : s >= EASE + POINTS ? POINTS - 1 : s - EASE;
            const v = s < EASE ? (line[band] * (s + 1)) / 4 : s >= EASE + POINTS ? (line[band] * (SHOWN - s)) / 4 : line[band];
            return (v * A) / 255;
          });
          const lifted = zs.some((z) => z > 0.05);
          const ridge = xs.map((x, s) => "L" + p(x, y, zs[s])).join("");
          if (lifted && i !== 0) out += `<path d="M${p(FLAT, y, 0)}${ridge}L${p(FLAT + SPAN, y, 0)}Z" fill="#000"/>`;
          out += `<path d="M${p(0, y, 0)}L${p(FLAT, y, 0)}${ridge}L${p(FLAT + SPAN, y, 0)}L${p(L, y, 0)}" fill="none" stroke="#eee" stroke-width="${width}" stroke-linejoin="bevel"${alpha < 1 ? ` stroke-opacity="${f(alpha)}"` : ""}/>`;
        }
        return out;
      },
    };
  },
};
