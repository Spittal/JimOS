// The metronome's tempo page (modules/metronome/metronome.c, draw(), and the UI kit's blocks) laid on the floor, as its
// playing golden: 120 BPM in 4/4, the accent groove at +60, the click at 49%. The BPM huge and raised, flashing white on
// the bar's first beat; a tile a beat, the beat playing lit and fading over its length, popping up as it clicks; the
// groove's marks under them, a mark a sixteenth as tall as its velocity, the playhead sweeping over them. The transport
// starts at the first click; the clicks are its notes, the bar's first an octave up.
import type { Note, Scene } from "@/home/splash/scene";
import {
  BLACK, DARK, ENC, GREEN565, GREY, WHITE, YELLOW, block, blockRow, css, fill, glass, mix, slab, sides, stage, text,
} from "@/home/splash/page";

const BPM = 120, BEATS = 4, START = 0.5, BEAT_S = 60 / BPM;
const CLICKS: Note[] = Array.from({ length: 11 }, (_, k) => ({ at: START + k * BEAT_S, len: 0.04, pitch: k % BEATS ? 24 : 36 }));

const X0 = 6, X1 = 311, TOP = 6;
const PX = 182, PW = X1 - PX, GAP = 4, TY = TOP + 2, TH = 20, TW = Math.trunc((PW - GAP * (BEATS - 1)) / BEATS);
const LY = TY + TH + 6, LH = 16, SY = LY + LH + 2, STEPS = BEATS * 4, SPAN = PW - 3;
// The accent groove at +60 (the core's table, as its golden draws it): each sixteenth's height.
const MARKS = [16, 11, 13, 11, 15, 11, 13, 11, 16, 11, 13, 11, 15, 11, 13, 11];
const RAISE = 3; // the BPM's height off the glass, its walls in slices half a pixel apart
const blue = ENC[0], orange = ENC[3];

// What never changes: the ".0" and "bpm", the groove's line and marks, the click's words, the blocks.
const FLAT = text(X0 + 102 + 8, TOP + 23, 3, ".0", mix(BLACK, blue, 170)) + text(X0 + 102 + 10, TOP + 4, 1, "bpm", GREY) +
  fill(PX, SY, X1, SY + 1, DARK) +
  fill(PX, SY + 7, PX + 4, SY + 11, GREEN565) + text(PX + 9, SY + 6, 1, "click on", WHITE);
const BLOCKS = (e: number, x0: number, x1: number) => {
  const y0 = 68, y1 = 126;
  if (e === 0) return block(x0, y0, x1, y1, 0, "tempo", "120.0", { kind: "slider", at: 12000 - 4000, of: 26000 });
  if (e === 1) return block(x0, y0, x1, y1, 1, "meter", "4/4", { kind: "dots", at: 4, of: 7 });
  if (e === 2) return block(x0, y0, x1, y1, 2, "groove", "+60", { kind: "text", note: "accent" });
  return block(x0, y0, x1, y1, 3, "click", "49%", { kind: "stairs", at: 49, of: 100 });
};

export const metronome: Scene = {
  id: "metronome", crumb: "TEMPO / TEMPO", label: "The tempo page, its beats lighting on time", notes: CLICKS,
  create() {
    const s = stage(X0, TOP - 4, X1, 126, 14);
    let still = s.open + glass(s, 0, 0, 317, 130) + `<g transform="${s.flat(0)}">${FLAT}</g>`;
    for (let q = 0; q < STEPS; q++) {
      const qx = PX + Math.trunc((q * SPAN) / STEPS);
      still += slab(s, qx, LY + LH - MARKS[q], qx + 3, LY + LH, 0, 1, q % 4 ? mix(BLACK, orange, 150) : orange);
    }
    // The first tile's accent: a bar over it.
    still += slab(s, PX, TY - 4, PX + TW, TY - 2, 0, 1, YELLOW);
    const blocks = blockRow(s, 2, BLOCKS);
    // The BPM's walls: the digits stacked down from their top, dimmer.
    const walls = Array.from({ length: RAISE * 2 }, (_, i) =>
      `<g transform="${s.flat(i / 2)}">${text(X0, TOP + 2, 6, "120", mix(BLACK, blue, 70))}</g>`).join("");
    return {
      render(env) {
        const run = env.t >= START;
        const beats = run ? (env.t - START) / BEAT_S : 0;
        const now = Math.floor(beats) % BEATS, fade = run ? Math.trunc((beats % 1) * 256) : 256;
        const flash = run && now === 0 ? mix(WHITE, blue, fade < 128 ? fade * 2 : 256) : blue;
        let out = still + walls + `<g transform="${s.flat(RAISE)}">${text(X0, TOP + 2, 6, String(BPM), flash)}</g>`;
        // The groove's playhead over the bar.
        if (run) {
          const hx = PX + Math.trunc(((beats % BEATS) / BEATS) * (PW - 1));
          out += `<g transform="${s.flat(1)}">${fill(PX, SY, hx, SY + 1, ENC[1])}${fill(hx, LY - 2, hx + 1, SY + 2, WHITE)}</g>`;
        }
        // The bar: a tile a beat, the one playing lit and fading, popping up on its click.
        for (let b = 0; b < BEATS; b++) {
          const tx = PX + b * (TW + GAP), lit = run && b === now;
          const c = lit ? mix(b === 0 ? YELLOW : ENC[2], DARK, fade) : DARK;
          const h = 1.5 + (lit ? 5 * Math.exp(-(beats % 1) * 5) : 0);
          out += sides(s, tx, TY, tx + TW, TY + TH, 0, h, css(mix(BLACK, c, 160)), css(mix(BLACK, c, 96))) +
            `<g transform="${s.flat(h)}">${fill(tx, TY, tx + TW, TY + TH, c)}` +
            text(tx + Math.trunc((TW - 5) / 2), TY + TH / 2 - 3, 1, String(b + 1), lit && fade < 160 ? BLACK : GREY) + "</g>";
        }
        return out + blocks + "</g>";
      },
    };
  },
};
