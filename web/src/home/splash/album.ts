// The album (modules/recorder/recorder.c, draw()) laid on the floor beside the tape: once the tape holds its eight
// takes, it is bounced to the album over one pass. "rec" and the time in red while it records, the length and the room
// dim under them, the overview framed: a column a pixel, as loud as the mix was there, red while recording and orange
// after, the white head on it.
import { BLACK, ENC, GREY, WHITE, css, fill, glass, mix, sides, stage, text, textWidth } from "@/home/splash/page";

const RED = 0xf800, ORANGE = ENC[3], LINE = 0x2104;
const X0 = 6, X1 = 314, TOP = 6, OY = TOP + 40, OH = 50, MID = OY + OH / 2;

const time = (s: number) => {
  const tenths = Math.floor(s * 10), sec = Math.floor(tenths / 10);
  return `${Math.floor(sec / 60)}:${String(sec % 60).padStart(2, "0")}.${tenths % 10}`;
};

export interface AlbumState {
  recording: boolean;
  pos: number;        // seconds into the recording
  length: number;     // seconds recorded
  full: number;       // the pass's length: the overview spans it
  peaks: Float32Array; // the mix's level across the pass, 0..1 a bin
}

const s = stage(0, 0, 320, OY + OH + 6, 6);
const STILL = s.open + glass(s, 0, 0, 320, OY + OH + 6) +
  `<g transform="${s.flat(0)}">${text(X1 - textWidth(1, "room 6:00.0"), TOP + 18, 1, "room 6:00.0", GREY)}` +
  `<path d="M${X0 + 0.5} ${OY + 0.5}H${X1 - 0.5}V${OY + OH - 0.5}H${X0 + 0.5}Z" fill="none" stroke="${css(LINE)}"/></g>`;

export function renderAlbum(a: AlbumState) {
  const colour = a.recording ? RED : WHITE;
  let out = STILL + `<g transform="${s.flat(0)}">` +
    text(X0, TOP, 2, a.recording ? "rec" : "stop", colour) + text(X0 + 60, TOP, 2, time(a.pos), colour) +
    text(X0 + 60, TOP + 18, 1, `/ ${time(a.length)}`, GREY) + "</g>";
  // The overview, its columns raised as they are loud.
  const w = X1 - X0, n = a.peaks.length;
  const recorded = Math.min(w, Math.floor((a.length / a.full) * w));
  const c = a.recording ? RED : ORANGE;
  let walls = "", tops = "";
  for (let x = 0; x < recorded; x += 2) {
    const grain = Math.sin(x * 12.9898) * 43758.5453;
    const v = a.peaks[Math.min(n - 1, Math.floor((x / w) * n))] * (0.55 + 0.45 * (grain - Math.floor(grain)));
    const h = Math.round(v * (OH / 2 - 2));
    if (h < 1) continue;
    const z = 0.5 + v * 3;
    walls += sides(s, X0 + x, MID - h, X0 + x + 2, MID + h + 1, 0, z, css(mix(BLACK, c, 140)), css(mix(BLACK, c, 80)));
    tops += `<g transform="${s.flat(z)}">${fill(X0 + x, MID - h, X0 + x + 2, MID + h + 1, c)}</g>`;
  }
  out += walls + tops;
  const hx = X0 + Math.floor((a.pos / a.full) * w);
  out += `<g transform="${s.flat(4)}">${fill(hx, OY - 2, hx + 1, OY + OH + 2, WHITE)}</g>`;
  return out + "</g>";
}
