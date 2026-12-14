// The unit, drawn for the front page (the owner, 2026-12-14): a white line drawing seen from above, in millimetres,
// no labels. A grid of 17 columns by 6 rows of 15.3 mm cells and a strip at the right: the speaker (2 x 2) and the
// volume at the left, the screen (4 x 2), the four encoders on their plates (2 x 2 each), two keys at the right; a row
// of 17 keys; three keys and the black keys, a button each; the transport and the 14 white keys, two rows tall (F3 to E5,
// docs/hardware/keys.md); no grilles or lights. Unit.vue draws it: its screen shows the module most recently shown on the
// page, its keys press as the instrument plays; the encoders turn a little (SMIL).
import { f } from "../lib/jim";

export const UNIT_W = 282, UNIT_D = 100;
const X0 = 4.4, Y0 = 4.1, P = 15.3, GAP = 0.55, R = 1.7;
const LINE = "#ffffff", THIN = 0.32;

/** A cell's rectangle: columns c..c+w, rows r..r+h, inset by the gap. */
const cell = (c: number, r: number, w = 1, h = 1) =>
  ({ x: X0 + c * P + GAP, y: Y0 + r * P + GAP, w: w * P - 2 * GAP, h: h * P - 2 * GAP });
type Rect = ReturnType<typeof cell>;
const outline = (q: Rect, rx = R) =>
  `<rect x="${f(q.x)}" y="${f(q.y)}" width="${f(q.w)}" height="${f(q.h)}" rx="${f(rx)}"/>`;
const ring = (x: number, y: number, r: number) => `<circle cx="${f(x)}" cy="${f(y)}" r="${f(r)}"/>`;
const centre = (q: Rect): [number, number] => [q.x + q.w / 2, q.y + q.h / 2];

/** A key the keyboard plays: its outline (lit while held) and what's inside it. */
export interface Key { midi: number; rect: { x: number; y: number; width: number; height: number; rx: number }; inside: string }
const played = (q: Rect, inside: string, midi: number): Key =>
  ({ midi, rect: { x: f(q.x), y: f(q.y), width: f(q.w), height: f(q.h), rx: f(R) }, inside });

/** The unit in parts: `frame`, everything that never changes (an SVG string, the encoders turning by SMIL);
 * `keys`, the keyboard; `display`, where the screen's picture goes (320 x 160 units, at x, y, scaled by k). */
function build() {
  let s = `<rect x="0" y="0" width="${UNIT_W}" height="${UNIT_D}" rx="3.5" stroke-width="0.5"/>`;
  const keys: Key[] = [];

  // The speaker's plate.
  s += outline(cell(0, 0, 2, 2));
  // The volume: a plate with its knob.
  const vol = cell(2, 0, 2, 1);
  s += outline(vol) + ring(vol.x + 5.4, vol.y + vol.h / 2, 3.6);
  s += outline(cell(2, 1)) + outline(cell(3, 1));

  // The screen's glass.
  const sc = cell(4, 0, 4, 2);
  s += outline(sc, 1.2);
  // The encoders: a plate each, the collar, the cap and its mark.
  for (let i = 0; i < 4; i++) {
    const pl = cell(8 + i * 2, 0, 2, 2), [x, y] = centre(pl);
    const swing = [35, -25, 50, -40][i];
    s += outline(pl) + ring(x, y, 7.6) + ring(x, y, 5) +
      `<g transform="translate(${f(x)} ${f(y)})"><g><path d="M-2.6 0H2.6" stroke-width="0.9" stroke-linecap="round"/>` +
      `<animateTransform attributeName="transform" type="rotate" dur="9s" repeatCount="indefinite" values="-45;${-45 + swing};-45" ` +
      `keyTimes="0;0.5;1" calcMode="spline" keySplines="0.45 0 0.55 1;0.45 0 0.55 1"/></g></g>`;
  }
  s += outline(cell(16, 0)) + outline(cell(16, 1));

  // The row of 17; lift, drop, split; the black keys.
  for (let c = 0; c < 17; c++) s += outline(cell(c, 2));
  for (let c = 0; c < 3; c++) s += outline(cell(c, 3));
  const whites = [53, 55, 57, 59, 60, 62, 64, 65, 67, 69, 71, 72, 74, 76]; // F3 to E5
  const by = Y0 + 3.5 * P;
  // Each black key its own button, from its group's edge or halfway to its neighbour to the next, its cap on the
  // boundary of the white keys below it; the keyboard's gaps (B-C, E-F) part the groups.
  for (const group of [[1, 2, 3], [5, 6], [8, 9, 10], [12, 13]]) {
    const start = 3 + group[0] - 1, end = 3 + group[group.length - 1] + 1;
    group.forEach((b, i) => {
      const from = i ? 3 + (group[i - 1] + b) / 2 : start, to = i < group.length - 1 ? 3 + (b + group[i + 1]) / 2 : end;
      keys.push(played(cell(from, 3, to - from, 1), ring(X0 + (3 + b) * P, by, 3.4), whites[b - 1] + 1));
    });
  }
  // The transport, the arrows and shift; the white keys, two rows tall, a recess in each.
  for (let c = 0; c < 3; c++) s += outline(cell(c, 4)) + outline(cell(c, 5));
  whites.forEach((m, i) => {
    const q = cell(3 + i, 4, 1, 2), w = q.w - 4.8;
    keys.push(played(q, outline({ x: q.x + 2.4, y: q.y + 2.4, w, h: q.h - 4.8 }, w / 2), m));
  });

  // The display: 320 x 160 in the glass, its picture above the bar.
  const dh = sc.h - 3.2, dw = dh * 2;
  return { frame: s, keys, display: `translate(${f(sc.x + (sc.w - dw) / 2)} ${f(sc.y + 1.6)}) scale(${f(dw / 320)})` };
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
