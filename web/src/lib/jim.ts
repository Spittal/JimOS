// The unit's own isometric (core/gfx/include/jim/iso.h), for drawings that must look as the unit draws them: x runs
// down-right, y down-left, z up, and a step of x or y is one pixel across and half a pixel down (2:1). Faces are lit
// from the left: the top at its glow, the left face 5/8 of it, the right 3/8, each a tint of the colour over black.

export type RGB = [number, number, number];

/** The colours modules draw their art in (fabric/screen.c, gears/screen.c): brighter tints of the encoders'. */
export const ART = {
  blue: [0x5b, 0x8d, 0xff] as RGB,
  green: [0x1f, 0xe3, 0x9a] as RGB,
  white: [0xee, 0xee, 0xee] as RGB,
  orange: [0xff, 0xa6, 0x00] as RGB,
};

export const hex = ([r, g, b]: RGB) =>
  "#" + [r, g, b].map((v) => Math.max(0, Math.min(255, Math.round(v))).toString(16).padStart(2, "0")).join("");

/** jim_blend over black: the colour at `level` of 256. */
export const tint = (c: RGB, level: number) => hex(c.map((v) => (v * level) / 256) as RGB);

export const f = (n: number) => Number(n.toFixed(2));

/** A point on the screen, in pixels, from the plane (pixels), about an origin. */
export const at = (x: number, y: number, z: number, ox = 0, oy = 0): [number, number] => [ox + x - y, oy + (x + y) / 2 - z];

/** The transform that draws the plane at height z with its origin at (ox, oy) on the screen, `k` times the plane's
 * scale: draw in plane coordinates inside it (and rotate there); the projection is affine on a plane. */
export const planeAt = (ox: number, oy: number, k = 1) => `matrix(${f(k)} ${f(k / 2)} ${f(-k)} ${f(k / 2)} ${f(ox)} ${f(oy)})`;

export const poly = (pts: Array<[number, number]>, closed = true) =>
  "M" + pts.map(([x, y]) => `${f(x)} ${f(y)}`).join("L") + (closed ? "Z" : "");

/** jim_iso_draw_box: a box at (x, y, z) of size (w, d, h), its three faces lit from the left, then outlined. */
export function box(x: number, y: number, z: number, w: number, d: number, h: number, colour: RGB, glow: number,
  ox: number, oy: number) {
  const p = (a: number, b: number, c: number) => at(a, b, c, ox, oy);
  const top = [p(x, y, z + h), p(x + w, y, z + h), p(x + w, y + d, z + h), p(x, y + d, z + h)];
  // The faces toward the camera: +y (left on the screen) and +x (right).
  const left = [p(x, y + d, z + h), p(x + w, y + d, z + h), p(x + w, y + d, z), p(x, y + d, z)];
  const right = [p(x + w, y, z + h), p(x + w, y + d, z + h), p(x + w, y + d, z), p(x + w, y, z)];
  const outline = [p(x, y, z + h), p(x + w, y, z + h), p(x + w, y, z), p(x + w, y + d, z), p(x, y + d, z), p(x, y + d, z + h)];
  const edges = [p(x + w, y + d, z + h), p(x + w, y + d, z)];
  return {
    faces: [
      { d: poly(left), fill: tint(colour, (glow * 5) / 8) },
      { d: poly(right), fill: tint(colour, (glow * 3) / 8) },
      { d: poly(top), fill: tint(colour, glow) },
    ],
    // The silhouette and the inner edges, in the colour.
    lines: poly(outline) + "M" + `${f(top[2][0])} ${f(top[2][1])}L${f(top[1][0])} ${f(top[1][1])}` +
      `M${f(top[2][0])} ${f(top[2][1])}L${f(top[3][0])} ${f(top[3][1])}` +
      `M${f(edges[0][0])} ${f(edges[0][1])}L${f(edges[1][0])} ${f(edges[1][1])}`,
    stroke: hex(colour),
  };
}
