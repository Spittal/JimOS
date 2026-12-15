// The USB in (modules/input_usb/input_usb.c, visual(), and the UI kit's scope and blocks) laid on the floor: a
// computer's sound coming in. "monitoring" and the gain over the scope, the scope scrolling a column every 1024 frames
// (23 ms, the last 1.5 s), each column the min and max it heard, in white, the gain's encoder; under it the gain's
// block, alone (the other encoders are unused). The scope's columns rise as raised slabs, as loud as they were.
import type { Note, Scene } from "@/home/splash/scene";
import { BLACK, BLOCKS_X, BLOCKS_Y0, BLOCKS_Y1, BLOCK_W, ENC, block, css, fill, glass, mix, sides, stage, text, textWidth, WHITE } from "@/home/splash/page";

const COLUMNS = 64, COLUMN_S = 1024 / 44100;
const X0 = 0, X1 = 320, Y0 = 2, Y1 = 66;            // the visual's rect (page_area above the blocks)
const SY0 = Y0 + 4 + 7, SY1 = Y1 - 2;               // the scope
const MID = SY0 + Math.trunc((SY1 - SY0) / 2), HALF = Math.trunc((SY1 - SY0) / 2) - 1;
const white = ENC[2];
const GAIN = "+6 dB";

// A song from the computer: a beat with a bass under it, eighths.
const SONG: Note[] = Array.from({ length: 22 }, (_, k) => ({ at: 0.3 + k * 0.25, len: 0.12, pitch: k % 4 === 2 ? 0 : 6 }));

// Deterministic noise for the waveform's shape.
const noise = (n: number) => {
  const x = Math.sin(n * 12.9898) * 43758.5453;
  return x - Math.floor(x);
};

export const usb: Scene = {
  id: "usb", crumb: "INPUT / USB IN", label: "Sound coming in over USB, on its scope", records: true, drums: true, notes: SONG,
  create() {
    const s = stage(0, 0, 320, 130, 8);
    let still = s.open + glass(s, 0, 0, 317, 130) + `<g transform="${s.flat(0)}">` +
      text(X0 + 2, Y0 + 2, 1, "monitoring", WHITE) + text(X1 - 2 - textWidth(1, GAIN), Y0 + 2, 1, GAIN, white) +
      fill(X0, MID, X1, MID + 1, mix(BLACK, white, 96));
    // The unused encoders' places: their faint fill; the gain's block, raised.
    for (let e = 0; e < 4; e++) {
      const x0 = BLOCKS_X[e], x1 = e === 3 ? 311 : x0 + BLOCK_W;
      if (e !== 2) still += fill(x0, BLOCKS_Y0, x1, BLOCKS_Y1, mix(BLACK, ENC[e], 12)) + fill(x0, BLOCKS_Y0, x1, BLOCKS_Y0 + 1, mix(BLACK, ENC[e], 60));
    }
    still += "</g>";
    const gx0 = BLOCKS_X[2], gx1 = gx0 + BLOCK_W;
    still += sides(s, gx0, BLOCKS_Y0, gx1, BLOCKS_Y1, 0, 2, css(mix(BLACK, white, 70)), css(mix(BLACK, white, 40))) +
      `<g transform="${s.flat(2)}">${block(gx0, BLOCKS_Y0, gx1, BLOCKS_Y1, 2, "gain", GAIN, { kind: "bar", at: 60, of: 128 })}</g>`;

    const ring = new Float32Array(COLUMNS); // each column's peak, 0..1
    let head = 0, filled = 0;
    return {
      render(env) {
        // A column every 23 ms: the newest at the right.
        while (filled <= env.t / COLUMN_S) {
          ring[head] = env.level > 0.02 ? env.level * (0.55 + 0.45 * noise(filled)) : 0;
          head = (head + 1) % COLUMNS;
          filled++;
        }
        let cols = "", walls = "";
        const w = X1 - X0;
        for (let i = 0; i < COLUMNS; i++) {
          const v = ring[(head + i) % COLUMNS];
          if (!v) continue;
          const a = X0 + Math.trunc((i * w) / COLUMNS), b = X0 + Math.trunc(((i + 1) * w) / COLUMNS) - (w >= 3 * COLUMNS ? 1 : 0);
          const h = Math.max(1, Math.round(v * HALF));
          const z = 1 + v * 4;
          walls += sides(s, a, MID - h, b, MID + h + 1, 0, z, css(mix(BLACK, white, 110)), css(mix(BLACK, white, 60)));
          cols += `<g transform="${s.flat(z)}">${fill(a, MID - h, b, MID + h + 1, white)}</g>`;
        }
        return still + walls + cols + "</g>";
      },
    };
  },
};
