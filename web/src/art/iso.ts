// Isometric line drawing for the site's illustrations, as the unit draws gears and fabric: solids lit in an encoder
// colour, sides darker, edges bright. Plain SVG strings made at build time; no script in the page.

export type Point3 = [number, number, number];
export type Point2 = [number, number];

const C = Math.cos(Math.PI / 6), S = Math.sin(Math.PI / 6);

/** x to the right and down, y to the left and down, z up: the unit's gears' camera. */
export const project = ([x, y, z]: Point3): Point2 => [(x - y) * C, (x + y) * S - z];

const fmt = (n: number) => Number(n.toFixed(2));
export const pathOf = (pts: Point2[]) => "M" + pts.map(([x, y]) => `${fmt(x)} ${fmt(y)}`).join("L") + "Z";

export interface Face { d: string; fill: string; stroke: string; depth: number }

/** The SVG transform that draws the plane at height z: draw in plane coordinates (x, y) inside it, rotate there, and
 * the isometric projection follows (it is affine on a plane). */
export const plane = (z = 0) => `matrix(${fmt(C)} ${fmt(S)} ${fmt(-C)} ${fmt(S)} 0 ${fmt(-z)})`;

/** A prism: `outline` (counter-clockwise seen from above, in the plane) raised from z0 by h. Visible sides, then the top. */
export function prism(outline: Point2[], z0: number, h: number, colour: string, at: Point2 = [0, 0]): Face[] {
  const pts = outline.map(([x, y]) => [x + at[0], y + at[1]] as Point2);
  const faces: Face[] = [];
  pts.forEach((a, i) => {
    const b = pts[(i + 1) % pts.length];
    const nx = -(b[1] - a[1]), ny = b[0] - a[0]; // outward: the outline runs counter-clockwise on the page (y down)
    if (nx + ny <= 0) return; // faces away from the camera
    faces.push({
      d: pathOf([project([a[0], a[1], z0]), project([b[0], b[1], z0]), project([b[0], b[1], z0 + h]), project([a[0], a[1], z0 + h])]),
      fill: `color-mix(in srgb, ${colour} 38%, black)`,
      stroke: colour,
      depth: a[0] + a[1] + b[0] + b[1],
    });
  });
  faces.sort((p, q) => p.depth - q.depth);
  faces.push({
    d: pathOf(pts.map(([x, y]) => project([x, y, z0 + h]))),
    fill: `color-mix(in srgb, ${colour} 16%, black)`,
    stroke: colour,
    depth: Infinity,
  });
  return faces;
}

/** A gear's outline: `teeth` trapezoid teeth between radius `root` and `tip`, counter-clockwise from above. */
export function gearOutline(teeth: number, root: number, tip: number, phase = 0): Point2[] {
  const pts: Point2[] = [];
  const step = (2 * Math.PI) / teeth;
  for (let i = 0; i < teeth; i++) {
    const a = phase + i * step;
    for (const [f, r] of [[0, root], [0.18, tip], [0.48, tip], [0.66, root]] as const) {
      const t = a + f * step;
      pts.push([Math.cos(t) * r, -Math.sin(t) * r]); // -sin: counter-clockwise seen from above (y down the page)
    }
  }
  return pts;
}

export const circle = (r: number, n = 32): Point2[] =>
  Array.from({ length: n }, (_, i) => [Math.cos((i / n) * 2 * Math.PI) * r, -Math.sin((i / n) * 2 * Math.PI) * r]);

/** The bounds of every point in some faces' paths, for a viewBox with a margin. */
export function viewBox(faces: Face[], margin = 8): string {
  const nums = faces.flatMap((f) => f.d.match(/-?\d+(\.\d+)?/g)!.map(Number));
  const xs = nums.filter((_, i) => i % 2 === 0), ys = nums.filter((_, i) => i % 2 === 1);
  const x0 = Math.min(...xs) - margin, y0 = Math.min(...ys) - margin;
  return `${fmt(x0)} ${fmt(y0)} ${fmt(Math.max(...xs) + margin - x0)} ${fmt(Math.max(...ys) + margin - y0)}`;
}
