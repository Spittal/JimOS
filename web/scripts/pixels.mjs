// A bitmap's outline as closed polygons: every lit pixel's four edges, an edge shared by two lit pixels cancelled, the
// rest chained into loops, straight runs merged. One outline per connected shape, holes wound the other way, so a
// glyph or the logo renders with no seams between its pixels at any size.

/**
 * @param {number} w
 * @param {number} h
 * @param {(x: number, y: number) => boolean} lit
 * @returns {Array<Array<[number, number]>>} loops of corner points, y down
 */
export function pixelOutlines(w, h, lit) {
  const edges = new Map(); // "x,y" -> list of next corners
  const key = (x, y) => `${x},${y}`;
  const add = (x1, y1, x2, y2) => {
    const back = edges.get(key(x2, y2));
    const at = back?.findIndex(([x, y]) => x === x1 && y === y1) ?? -1;
    if (at >= 0) { // the neighbour's edge, the other way: both inside the shape
      back.splice(at, 1);
      if (!back.length) edges.delete(key(x2, y2));
      return;
    }
    const out = edges.get(key(x1, y1)) ?? [];
    out.push([x2, y2]);
    edges.set(key(x1, y1), out);
  };
  for (let y = 0; y < h; y++) {
    for (let x = 0; x < w; x++) {
      if (!lit(x, y)) continue;
      add(x, y, x + 1, y); add(x + 1, y, x + 1, y + 1); add(x + 1, y + 1, x, y + 1); add(x, y + 1, x, y);
    }
  }
  const loops = [];
  while (edges.size) {
    const [startKey, firstOut] = edges.entries().next().value;
    const start = startKey.split(",").map(Number);
    const loop = [start];
    let [cx, cy] = start, [nx, ny] = firstOut[0];
    for (;;) {
      const out = edges.get(key(cx, cy));
      out.splice(out.findIndex(([x, y]) => x === nx && y === ny), 1);
      if (!out.length) edges.delete(key(cx, cy));
      if (nx === start[0] && ny === start[1]) break;
      loop.push([nx, ny]);
      [cx, cy] = [nx, ny];
      [nx, ny] = edges.get(key(cx, cy))[0];
    }
    loops.push(loop.filter((p, i) => { // drop a corner in the middle of a straight run
      const a = loop[(i + loop.length - 1) % loop.length], b = loop[(i + 1) % loop.length];
      return !((a[0] === p[0] && p[0] === b[0]) || (a[1] === p[1] && p[1] === b[1]));
    }));
  }
  return loops;
}
