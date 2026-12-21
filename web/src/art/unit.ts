// The unit, drawn for the front page (the owner, 2026-12-14): a white line drawing seen from above, in millimetres,
// no labels. A grid of 17 columns by 6 rows of 15.3 mm cells and a strip at the right: the speaker (2 x 2) and the
// volume at the left, the screen (4 x 2), the four encoders on their plates (2 x 2 each), two keys at the right; a row
// of 17 keys; three keys and the black keys, a button each; the transport and the 14 white keys, two rows tall (F3 to E5,
// docs/hardware/keys.md); no grilles or lights. Each key carries its legend as the unit's keys print theirs (a number
// above, a coloured mark below), drawn in JimOS's own marks and font (core/ui/src/ui.c's key marks, core/gfx's 5x7,
// pixel by pixel: the owner, 2026-12-20), so a key looks as the screen's help shows it. Unit.vue draws it: its screen
// shows the module most recently shown on the page, its keys press as the instrument plays; the encoders turn a little
// (SMIL).
//
// The drawing is data first (`SHAPES`): outlines, rings and the encoders' marks, and every control by its name in
// jim/input.h. The SVG here is printed from it, and so is the stage's table (web/scripts/gen-unit.mjs writes
// platform/host/stage/unit_shapes.c), so `jimos watch` and its recordings show this same unit (issue #107).
import { f } from "./jim.ts";
import keyMarks from "../generated/key-marks.json" with { type: "json" };
import palette from "../generated/palette.json" with { type: "json" };

export const UNIT_W = 282, UNIT_D = 100;
const X0 = 4.4, Y0 = 4.1, P = 15.3, GAP = 0.55, R = 1.7;
const LINE = "#ffffff", THIN = 0.32;

/** A shape of the drawing, in millimetres. `rect`: an outline, its corners rounded by rx (`width`: its stroke, when
 * not the drawing's thin line); `ring`: a circle; `mark`: an encoder's pointer, a line through its centre `half` long
 * each way, `width` thick with round caps, at `angle` degrees (clockwise from pointing right) when at rest; `dot`: a
 * filled rectangle in `colour`, a run of a legend's pixels. */
export type Shape =
  | { kind: "rect"; x: number; y: number; w: number; h: number; rx: number; width?: number }
  | { kind: "dot"; x: number; y: number; w: number; h: number; colour: string }
  | { kind: "ring"; cx: number; cy: number; r: number }
  | { kind: "mark"; cx: number; cy: number; half: number; width: number; angle: number };
type Rect = Extract<Shape, { kind: "rect" }>;

/** A control: its name in jim/input.h, the shape lit while it is held (and the one a click lands in), what is drawn
 * inside it, and its legend (dots). A note key also carries its MIDI note. */
export interface Control { name: string; lit: Shape; inside: Shape[]; legend: Shape[]; midi?: number }

// ---- the legends ----------------------------------------------------------------------------------------------------

type Mark = { glyph?: string; rows?: number[]; width?: number; colour: number };
const MARKS = keyMarks.marks as Record<string, Mark>;
const GLYPHS = keyMarks.glyphs as Record<string, number[]>;
const WIDTHS = keyMarks.widths as Record<string, number>; // proportional (issue #113)
const RED = "#eb3c32"; // core/ui's mark colour 3 (jim_ui_key_icon)
/** core/ui's mark colours, by jim_ui_key_icon's numbers: white, green, orange, red, blue. */
const MARK_COLOURS = [LINE, palette.encoder[1], palette.encoder[3], RED, palette.encoder[0]];

/** A line of a legend: a key mark of ui.c (its name after JIM_UI_KEY_) or text in the 5x7 font; in the mark's own
 * colour unless `colour` says (the keys' print: synth blue, drum green, tape and the tape's tools red). */
type Line = { mark?: string; text?: string; colour?: string };
const BLUE = palette.encoder[0], GREEN = palette.encoder[1];
const number = (n: string, mark: string): Line[] => [{ text: n }, { mark }];
const LEGENDS: Record<string, Line[]> = {
  help: [{ mark: "HELP" }], tempo: [{ mark: "TEMPO" }],
  synth: [{ mark: "SYNTH", colour: BLUE }], drum: [{ mark: "DRUM", colour: GREEN }], tape: [{ mark: "TAPE", colour: RED }],
  mixer: [{ mark: "MIXER" }],
  t1: [{ text: "1" }], t2: [{ text: "2" }], t3: [{ text: "3" }], t4: [{ text: "4" }],
  s1: number("1", "IN"), s2: number("2", "OUT"), s3: number("3", "LOOP"), s4: number("4", "TRICK_TAPE"),
  s5: number("5", "TRICK_REVERSE"), s6: number("6", "TRICK_DOTS"), s7: [{ text: "7" }, { text: "M1" }],
  s8: [{ text: "8" }, { text: "M2" }], seq: [{ mark: "SEQ" }],
  lift: [{ mark: "LIFT", colour: RED }, { text: "1-4" }], drop: [{ mark: "DROP", colour: RED }, { text: "." }],
  split: [{ mark: "SPLIT", colour: RED }, { text: "JOIN" }],
  rec: [{ mark: "REC" }], play: [{ mark: "PLAY" }], stop: [{ mark: "STOP" }],
  left: [{ mark: "LEFT" }], right: [{ mark: "RIGHT" }], shift: [{ text: "SHIFT" }],
  mic: [{ mark: "MIC", colour: RED }], usb: [{ mark: "COM" }, { text: "COM" }],
};

/** A line's pixels: rows of booleans, and its colour. */
function pixels(line: Line): { rows: boolean[][]; colour: string } {
  if (line.text !== undefined || MARKS[line.mark!].glyph) {
    const text = line.text ?? MARKS[line.mark!].glyph!;
    const rows = Array.from({ length: 7 }, (_, r) => [...text].flatMap((ch, i) => {
      const bits = GLYPHS[ch]?.[r] ?? 0;
      const cells = [16, 8, 4, 2, 1].slice(0, WIDTHS[ch] ?? 5).map((b) => (bits & b) !== 0);
      return i < text.length - 1 ? [...cells, false] : cells;
    }));
    return { rows, colour: line.colour ?? (line.mark ? MARK_COLOURS[MARKS[line.mark].colour] : LINE) };
  }
  const m = MARKS[line.mark!], w = m.width ?? 5;
  return { rows: m.rows!.map((bits) => Array.from({ length: w }, (_, b) => (bits & (1 << (w - 1 - b))) !== 0)),
    colour: line.colour ?? MARK_COLOURS[m.colour] };
}

/** A key's legend in its rectangle: its lines stacked and centred, a pixel `px` millimetres (smaller when two lines
 * share the key, or a line is wide), each pixel run a dot. */
function legend(name: string, q: Rect): Shape[] {
  const lines = (LEGENDS[name] ?? []).map(pixels);
  if (!lines.length) return [];
  const big = /^t[1-4]$/.test(name);
  const widest = Math.max(...lines.map((l) => l.rows[0].length));
  const px = Math.min(big ? 0.85 : lines.length > 1 ? 0.45 : 0.75, (q.w - 4) / widest);
  const gap = 2 * px, height = lines.length * 7 * px + (lines.length - 1) * gap;
  const dots: Shape[] = [];
  let y = q.y + (q.h - height) / 2;
  for (const { rows, colour } of lines) {
    const x0 = q.x + (q.w - rows[0].length * px) / 2;
    rows.forEach((row, r) => {
      for (let c = 0; c < row.length;) {
        if (!row[c]) { c++; continue; }
        let end = c + 1;
        while (end < row.length && row[end]) end++;
        dots.push({ kind: "dot", x: x0 + c * px, y: y + r * px, w: (end - c) * px, h: px, colour });
        c = end;
      }
    });
    y += 7 * px + gap;
  }
  return dots;
}

/** A cell's rectangle: columns c..c+w, rows r..r+h, inset by the gap. */
const cell = (c: number, r: number, w = 1, h = 1): Rect =>
  ({ kind: "rect", x: X0 + c * P + GAP, y: Y0 + r * P + GAP, w: w * P - 2 * GAP, h: h * P - 2 * GAP, rx: R });
const ring = (cx: number, cy: number, r: number): Shape => ({ kind: "ring", cx, cy, r });
const centre = (q: Rect): [number, number] => [q.x + q.w / 2, q.y + q.h / 2];

/** A note key's name in jim/input.h: "f3", "f3#" ... "e5". */
const noteName = (midi: number) => {
  const n = ["c", "c#", "d", "d#", "e", "f", "f#", "g", "g#", "a", "a#", "b"][midi % 12];
  return n[0] + String(Math.floor(midi / 12) - 1) + n.slice(1);
};

/** The unit as shapes: `frame`, what never lights (in drawing order); `controls`, every key and encoder; `display`,
 * where the screen's 320 x 160 picture goes. */
function shapes() {
  const frame: Shape[] = [{ kind: "rect", x: 0, y: 0, w: UNIT_W, h: UNIT_D, rx: 3.5, width: 0.5 }];
  const controls: Control[] = [];
  /** A key whose outline is part of the frame (drawn with it, in its order). */
  const framed = (name: string, q: Rect) => { frame.push(q); controls.push({ name, lit: q, inside: [], legend: legend(name, q) }); };

  // The speaker's plate.
  frame.push(cell(0, 0, 2, 2));
  // The volume: a plate with its knob; help and tempo below it.
  const vol = cell(2, 0, 2, 1);
  frame.push(vol, ring(vol.x + 5.4, vol.y + vol.h / 2, 3.6));
  framed("help", cell(2, 1));
  framed("tempo", cell(3, 1));

  // The screen's glass.
  const sc = { ...cell(4, 0, 4, 2), rx: 1.2 };
  frame.push(sc);
  // The encoders: a plate each, the collar, the cap (lit while pressed) and its mark.
  for (let i = 0; i < 4; i++) {
    const pl = cell(8 + i * 2, 0, 2, 2), [x, y] = centre(pl), cap = ring(x, y, 5);
    frame.push(pl, ring(x, y, 7.6), cap, { kind: "mark", cx: x, cy: y, half: 2.6, width: 0.9, angle: -45 });
    controls.push({ name: `enc${i + 1}`, lit: cap, inside: [], legend: [] });
  }
  framed("mic", cell(16, 0));
  framed("usb", cell(16, 1));

  // The row of 17; lift, drop, split; the black keys.
  const row = ["synth", "drum", "tape", "mixer", "t1", "t2", "t3", "t4", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "s8",
    "seq"];
  row.forEach((name, c) => framed(name, cell(c, 2)));
  ["lift", "drop", "split"].forEach((name, c) => framed(name, cell(c, 3)));
  const whites = [53, 55, 57, 59, 60, 62, 64, 65, 67, 69, 71, 72, 74, 76]; // F3 to E5
  const by = Y0 + 3.5 * P;
  // Each black key its own button, from its group's edge or halfway to its neighbour to the next, its cap on the
  // boundary of the white keys below it; the keyboard's gaps (B-C, E-F) part the groups.
  for (const group of [[1, 2, 3], [5, 6], [8, 9, 10], [12, 13]]) {
    const start = 3 + group[0] - 1, end = 3 + group[group.length - 1] + 1;
    group.forEach((b, i) => {
      const from = i ? 3 + (group[i - 1] + b) / 2 : start, to = i < group.length - 1 ? 3 + (b + group[i + 1]) / 2 : end;
      const midi = whites[b - 1] + 1;
      controls.push({ name: noteName(midi), lit: cell(from, 3, to - from, 1), inside: [ring(X0 + (3 + b) * P, by, 3.4)], legend: [], midi });
    });
  }
  // The transport, the arrows and shift; the white keys, two rows tall, a recess in each.
  for (let c = 0; c < 3; c++) {
    framed(["rec", "play", "stop"][c], cell(c, 4));
    framed(["left", "right", "shift"][c], cell(c, 5));
  }
  whites.forEach((m, i) => {
    const q = cell(3 + i, 4, 1, 2), w = q.w - 4.8;
    controls.push({ name: noteName(m), lit: q, inside: [{ kind: "rect", x: q.x + 2.4, y: q.y + 2.4, w, h: q.h - 4.8, rx: w / 2 }], legend: [], midi: m });
  });

  // The display: 320 x 160 in the glass, its picture above the bar.
  const dh = sc.h - 3.2, dw = dh * 2;
  return { width: UNIT_W, depth: UNIT_D, thin: THIN, frame, controls, display: { x: sc.x + (sc.w - dw) / 2, y: sc.y + 1.6, w: dw, h: dh } };
}

export const SHAPES = shapes();

/** A shape as SVG. An encoder's mark turns a little and back, `swing` degrees, by SMIL. */
const svg = (s: Shape, swing = 0): string => {
  if (s.kind === "ring") return `<circle cx="${f(s.cx)}" cy="${f(s.cy)}" r="${f(s.r)}"/>`;
  if (s.kind === "dot") {
    return `<rect x="${f(s.x)}" y="${f(s.y)}" width="${f(s.w)}" height="${f(s.h)}" fill="${s.colour}" stroke="none"/>`;
  }
  if (s.kind === "rect") {
    return `<rect x="${f(s.x)}" y="${f(s.y)}" width="${f(s.w)}" height="${f(s.h)}" rx="${f(s.rx)}"` +
      (s.width === undefined ? "/>" : ` stroke-width="${f(s.width)}"/>`);
  }
  return `<g transform="translate(${f(s.cx)} ${f(s.cy)})"><g><path d="M${f(-s.half)} 0H${f(s.half)}" ` +
    `stroke-width="${f(s.width)}" stroke-linecap="round"/>` +
    `<animateTransform attributeName="transform" type="rotate" dur="9s" repeatCount="indefinite" ` +
    `values="${s.angle};${s.angle + swing};${s.angle}" ` +
    `keyTimes="0;0.5;1" calcMode="spline" keySplines="0.45 0 0.55 1;0.45 0 0.55 1"/></g></g>`;
};

/** A key the keyboard plays: its outline (lit while held) and what's inside it. */
export interface Key { midi: number; rect: { x: number; y: number; width: number; height: number; rx: number }; inside: string }

/** The unit in parts: `frame`, everything that never changes (an SVG string, the encoders turning by SMIL);
 * `keys`, the keyboard; `display`, where the screen's picture goes (320 x 160 units, at x, y, scaled by k). */
function build() {
  const swings = [35, -25, 50, -40];
  let marks = 0;
  const frame = SHAPES.frame.map((s) => svg(s, s.kind === "mark" ? swings[marks++] : 0)).join("") +
    `<g shape-rendering="crispEdges">${SHAPES.controls.flatMap((c) => c.legend).map((s) => svg(s)).join("")}</g>`;
  const keys: Key[] = SHAPES.controls.filter((c) => c.midi !== undefined).map((c) => {
    const q = c.lit as Rect;
    return { midi: c.midi!, rect: { x: f(q.x), y: f(q.y), width: f(q.w), height: f(q.h), rx: f(q.rx) },
      inside: c.inside.map((s) => svg(s)).join("") };
  });
  const d = SHAPES.display;
  return { frame, keys, display: `translate(${f(d.x)} ${f(d.y)}) scale(${f(d.w / 320)})` };
}

export const UNIT = { ...build(), line: LINE, thin: THIN };

/** A key's centre, by its column and row on the grid (the COM key is (16, 1), T1 (4, 2)). */
export const keyCentre = (c: number, r: number): [number, number] => [X0 + (c + 0.5) * P, Y0 + (r + 0.5) * P];
/** A key's rectangle as SVG attributes, by its column and row. */
export const keyRect = (c: number, r: number) => {
  const q = cell(c, r);
  return `x="${f(q.x)}" y="${f(q.y)}" width="${f(q.w)}" height="${f(q.h)}" rx="${f(R)}"`;
};

/** The whole unit as one SVG string, still: its screen showing `screen` (drawn in the display's 320 x 160). */
export function unitStill(screen = "") {
  const keys = UNIT.keys.map((k) => `<rect x="${k.rect.x}" y="${k.rect.y}" width="${k.rect.width}" height="${k.rect.height}" ` +
    `rx="${k.rect.rx}"/>${k.inside}`).join("");
  return `<g fill="none" stroke="${LINE}" stroke-width="${THIN}" stroke-linejoin="round">${UNIT.frame}${keys}</g>` +
    `<g transform="${UNIT.display}">${screen}</g>`;
}
