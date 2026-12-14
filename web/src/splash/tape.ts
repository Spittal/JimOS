// The carousel's eight-track tape: an isometric deck in the unit's projection, two reels, the tape past a head, and
// the tape page's lanes laid on its top (numbered 1-8, a white playhead). Each instrument the carousel shows takes a
// track while it plays: its waveform red as it records, its track's colour after (the owner, 2026-12-14). Not the
// tape module's own page, but drawn the way the unit draws: the same projection, light and colours.
import { ART, box, f, hex, planeAt, tint } from "../lib/jim";
import palette from "../generated/palette.json";

export const TAPE_VIEW = { x: -140, y: -16, w: 344, h: 190 };

const W = 200, D = 136, H = 8;            // the deck, plane pixels
const LANES = 8, LANE = 9, L0 = 60;       // the lanes' top edge
const X0 = 16, X1 = 192;                  // where a take starts and ends
export const BINS = 132;                  // a take's resolution
const REC = "#ff2a2a";
const GREY: [number, number, number] = [0x84, 0x82, 0x84];

const DECK = (() => {
  const b = box(0, 0, 0, W, D, H, GREY, 60, 0, 0);
  return b.faces.map((q) => `<path d="${q.d}" fill="${q.fill}"/>`).join("") +
    `<path d="${b.lines}" fill="none" stroke="${b.stroke}" stroke-width="1.1" stroke-linejoin="round"/>`;
})();

const REELS: Array<[number, number, number]> = [[50, 28, 22], [150, 28, 22]];
const circle = (r: number, n = 48) =>
  "M" + Array.from({ length: n }, (_, i) => `${f(r * Math.cos((2 * Math.PI * i) / n))} ${f(r * Math.sin((2 * Math.PI * i) / n))}`).join("L") + "Z";
const SPOKES = [0, 1, 2].map((k) => {
  const a = (2 * Math.PI * k) / 3;
  return `M${f(6 * Math.cos(a))} ${f(6 * Math.sin(a))}L${f(19 * Math.cos(a))} ${f(19 * Math.sin(a))}`;
}).join("");

// The deck's top, drawn flat in plane pixels (x along the lanes, y across), never changing.
const TOP_STATIC = (() => {
  let s = "";
  for (const [x, y, r] of REELS) {
    s += `<g transform="translate(${x} ${y})"><path d="${circle(r)}" fill="${tint(ART.white, 26)}" stroke="${hex(ART.white)}" stroke-width="1.1"/>` +
      `<path d="${circle(r * 0.7, 40)}" fill="none" stroke="${hex(ART.white)}" stroke-width="0.6" stroke-opacity="0.45"/></g>`;
  }
  // The tape: off the supply reel, past the head, onto the take-up.
  s += `<path d="M${REELS[0][0] - 2} ${REELS[0][1] + 22}L92 52L108 52L${REELS[1][0] + 2} ${REELS[1][1] + 22}" fill="none" stroke="${hex(ART.orange)}" stroke-width="1.3"/>`;
  s += `<path d="M92 48H108V56H92Z" fill="#000" stroke="${hex(ART.white)}" stroke-width="1.1"/>`;
  for (let i = 0; i <= LANES; i++) s += `<path d="M${X0} ${L0 + i * LANE}H${X1}" stroke="#3a393a" stroke-width="0.7"/>`;
  for (let b = 0; b <= 4; b++) s += `<path d="M${X0 + (b * (X1 - X0)) / 4} ${L0}V${L0 + LANES * LANE}" stroke="#3a393a" stroke-width="0.7"/>`;
  return s;
})();

export interface TapeState {
  pos: number;          // the playhead, 0..1 across a take
  recording: number;    // the track taking, or -1
  spin: number;         // the reels' turn, in turns
  fade: number;         // the takes' opacity, 0..1
  takes: Float32Array[]; // each track's level in BINS bins (0: nothing there)
}


/** One frame of the tape. */
export function renderTape(s: TapeState) {
  let top = TOP_STATIC;
  for (const [x, y] of REELS) {
    top += `<g transform="translate(${x} ${y}) rotate(${f(s.spin * 360)})"><path d="${SPOKES}" stroke="${hex(ART.white)}" stroke-width="1.5" stroke-linecap="round"/>` +
      `<path d="${circle(4.5, 20)}" fill="#000" stroke="${hex(ART.white)}" stroke-width="1.1"/></g>`;
  }
  for (let i = 0; i < LANES; i++) {
    const live = i === s.recording;
    top += `<text x="5" y="${L0 + i * LANE + LANE - 1.2}" font-family="JimOS 5x7" font-size="8" fill="${live ? REC : "#848284"}">${i + 1}</text>`;
    const take = s.takes[i];
    let d = "";
    const mid = L0 + i * LANE + LANE / 2, step = (X1 - X0) / BINS;
    for (let b = 0; b < BINS; b++) {
      const v = take[b];
      if (!v) continue;
      const a = Math.max(0.35, v * (LANE / 2 - 0.7) * (0.75 + 0.25 * Math.sin(b * 2.39 + i)));
      const x = X0 + b * step;
      d += `M${f(x)} ${f(mid - a)}V${f(mid + a)}`;
    }
    if (d) {
      top += `<path d="${d}" stroke="${live ? REC : palette.track[i]}" stroke-width="${f(step * 0.62)}"` +
        `${live ? "" : ` stroke-opacity="${f(s.fade)}"`}/>`;
    }
  }
  const x = X0 + s.pos * (X1 - X0);
  top += `<path d="M${f(x)} ${L0 - 4}V${L0 + LANES * LANE + 2}" stroke="#fff" stroke-width="1.3"/>`;
  if (s.recording >= 0) top += `<circle cx="116" cy="52" r="2.6" fill="${REC}"/>`;
  return DECK + `<g transform="${planeAt(0, -H)}">${top}</g>`;
}
