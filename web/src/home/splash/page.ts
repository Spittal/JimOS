// The flat pages' drawing (the UI kit's fills, text and blocks, jim/ui.h, core/ui/src/ui.c), in screen pixels, for
// scenes that lay a flat page on the floor in the unit's isometric: the drum kit's, the tempo's, the inputs', the album's.
import { at, f, poly } from "@/art/jim";
import type { Note } from "@/home/splash/scene";
import keyMarks from "@/generated/key-marks.json";
const WIDTHS = keyMarks.widths as Record<string, number>;

// ---- The unit's colours: RGB565, as the panel shows them. ----

export type C565 = number;
export const rgb = (r: number, g: number, b: number): C565 => ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
/** The UI kit's mix (ui.c): a to b by t of 256, in 565. */
export const mix = (a: C565, b: C565, t: number): C565 => {
  const r = ((a >> 11) * (256 - t) + (b >> 11) * t) >> 8;
  const g = (((a >> 5) & 63) * (256 - t) + ((b >> 5) & 63) * t) >> 8;
  const bl = ((a & 31) * (256 - t) + (b & 31) * t) >> 8;
  return (r << 11) | (g << 5) | bl;
};
export const css = (c: C565) => {
  const r = c >> 11, g = (c >> 5) & 63, b = c & 31;
  return "#" + [(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)].map((v) => v.toString(16).padStart(2, "0")).join("");
};
export const BLACK = 0, WHITE = 0xffff, GREY = 0x8410, DARK = 0x2104, YELLOW = 0xffe0, GREEN565 = 0x07e0;
/** jim_ui_encoder_colour: blue, green, white, orange. */
export const ENC: C565[] = [rgb(40, 120, 255), rgb(40, 220, 90), rgb(230, 230, 230), 0xfd20];

// ---- Drawing in screen pixels (jim_fill's x1, y1 exclusive), on the floor. ----

export const fill = (x0: number, y0: number, x1: number, y1: number, c: C565 | string) =>
  `<path d="M${x0} ${y0}H${x1}V${y1}H${x0}Z" fill="${typeof c === "string" ? c : css(c)}"/>`;
/** jim_text: the font at `scale`, its top-left at (x, y); capitals only, proportional (issue #113). Its em is 8 pixels (a glyph 7 high, its descent 1). */
export const text = (x: number, y: number, scale: number, s: string, c: C565 | string, extra = "") =>
  `<text x="${f(x)}" y="${f(y + 7 * scale)}" font-family="JimOS 5x7" font-size="${8 * scale}" fill="${typeof c === "string" ? c : css(c)}"${extra}>${s.toUpperCase()}</text>`;
/** jim_text_width: each glyph's width and a column, less the last column; a character the font lacks is a box, 5 wide. */
export const textWidth = (scale: number, s: string) => {
  let w = 0;
  for (const ch of s.toUpperCase()) w += (WIDTHS[ch] ?? 5) + 1;
  return w ? (w - 1) * scale : 0;
};

/** The crop of the screen laid on the floor, scaled to fill the art: draw screen pixels in `flat(z)` at height z. */
export function stage(x0: number, y0: number, x1: number, y1: number, rise = 0, margin = 2) {
  const w = x1 - x0, h = y1 - y0;
  const k = Math.min((320 - 2 * margin) / (w + h), (136 - 2 * margin) / ((w + h) / 2 + rise));
  // The plane's corners: left (0, h), right (w, 0), top (0, 0), bottom (w, h).
  const ox = (320 - k * (w - h)) / 2, oy = (136 - k * ((w + h) / 2 - rise)) / 2;
  return {
    k,
    open: `<g transform="translate(${f(ox)} ${f(oy)}) scale(${f(k)})">`,
    flat: (z = 0) => `matrix(1 0.5 -1 0.5 0 ${f(-z)}) translate(${-x0} ${-y0})`,
    /** A point of the screen at height z, in the group's units. */
    at: (x: number, y: number, z = 0) => at(x - x0, y - y0, z),
  };
}
export type Stage = ReturnType<typeof stage>;

/** A slab's two faces toward the eye (+y left, +x right), from z to z + h: its top is drawn flat at z + h. */
export function sides(s: Stage, x0: number, y0: number, x1: number, y1: number, z: number, h: number, left: string, right: string) {
  const p = (x: number, y: number, zz: number) => s.at(x, y, zz);
  return `<path d="${poly([p(x0, y1, z + h), p(x1, y1, z + h), p(x1, y1, z), p(x0, y1, z)])}" fill="${left}"/>` +
    `<path d="${poly([p(x1, y0, z + h), p(x1, y1, z + h), p(x1, y1, z), p(x1, y0, z)])}" fill="${right}"/>`;
}
/** A slab in a 565 colour: its top the colour, its faces lit from the left (5/8, 3/8), as jim_iso_draw_box. */
export const slab = (s: Stage, x0: number, y0: number, x1: number, y1: number, z: number, h: number, c: C565) =>
  sides(s, x0, y0, x1, y1, z, h, css(mix(BLACK, c, 160)), css(mix(BLACK, c, 96))) +
  `<g transform="${s.flat(z + h)}">${fill(x0, y0, x1, y1, c)}</g>`;

/** The screen itself under the picture: black glass, its edge a thin dark slab. */
export const glass = (s: Stage, x0: number, y0: number, x1: number, y1: number) =>
  sides(s, x0, y0, x1, y1, -3, 3, "#161516", "#0d0c0d") +
  `<g transform="${s.flat(0)}"><path d="M${x0} ${y0}H${x1}V${y1}H${x0}Z" fill="#000" stroke="#2a292a" stroke-width="0.8"/></g>`;

// ---- The UI kit's block (jim_ui_block_draw), flat. ----

export type Gauge =
  | { kind: "bar"; at: number; of: number }
  | { kind: "slider"; at: number; of: number }
  | { kind: "dots"; at: number; of: number }
  | { kind: "stairs"; at: number; of: number }
  | { kind: "text"; note: string }
  | { kind: "none" };

function gauge(x: number, y: number, w: number, g: Gauge, on: C565, off: C565) {
  switch (g.kind) {
    case "bar":
      return fill(x, y - 2, x + w, y + 1, off) + fill(x, y - 2, x + Math.trunc((g.at * w) / g.of), y + 1, on);
    case "slider": {
      const to = x + Math.trunc((g.at * (w - 1)) / g.of);
      return fill(x, y, x + w, y + 1, off) + fill(to - 1, y - 2, to + 1, y + 3, on);
    }
    case "dots": {
      let out = "";
      for (let i = 0; i < g.of && i * 9 + 5 <= w; i++) out += fill(x + i * 9, y - 2, x + i * 9 + 5, y + 2, i < g.at ? on : off);
      return out;
    }
    case "stairs": {
      let out = "";
      for (let i = 0; i < 10; i++) {
        const sx = x + Math.trunc((i * w) / 10), ex = x + Math.trunc(((i + 1) * w) / 10) - 2;
        out += fill(sx, y - 1 - Math.trunc((i * 2) / 3), ex, y + 2, g.at * 10 > i * g.of ? on : off);
      }
      return out;
    }
    case "text":
      return text(x, y - 7 + 2, 1, g.note, on);
    default:
      return "";
  }
}

/** A block: its encoder's colour, the label dim, the value big if it fits, the gauge. Its top 2 px the colour. */
export function block(x0: number, y0: number, x1: number, y1: number, e: number, label: string, value: string, g: Gauge) {
  const col = ENC[e], w = x1 - x0, h = y1 - y0;
  const scale = textWidth(2, value) <= w - 8 ? 2 : 1;
  const vy = y0 + 7 + 7 + (h >= 56 ? 7 : 4) + (scale === 1 ? 3 : 0);
  return fill(x0, y0, x1, y1, mix(BLACK, col, 22)) + fill(x0, y0, x1, y0 + 2, col) +
    text(x0 + 5, y0 + 7, 1, label, GREY) + text(x0 + 5, vy, scale, value, col) +
    gauge(x0 + 5, y1 - (h >= 56 ? 9 : 7), w - 10, g, col, DARK);
}

/** The page's row of four blocks (page_area: 6..311 across, 68..126 under a picture), raised as slabs, far to near. */
export const BLOCKS_X = [6, 83, 160, 237], BLOCK_W = 73, BLOCKS_Y0 = 68, BLOCKS_Y1 = 126;
export function blockRow(s: Stage, h: number, each: (e: number, x0: number, x1: number) => string) {
  let out = "";
  for (let e = 0; e < 4; e++) {
    const x0 = BLOCKS_X[e], x1 = e === 3 ? 311 : x0 + BLOCK_W, col = ENC[e];
    out += sides(s, x0, BLOCKS_Y0, x1, BLOCKS_Y1, 0, h, css(mix(BLACK, col, 70)), css(mix(BLACK, col, 40))) +
      `<g transform="${s.flat(h)}">${each(e, x0, x1)}</g>`;
  }
  return out;
}

/** The latest of the notes started by t, and how long ago. */
export function latest(notes: Note[], t: number) {
  let n: Note | null = null;
  for (const m of notes) if (m.at <= t && (!n || m.at >= n.at)) n = m;
  return n;
}
