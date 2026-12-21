import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { test } from "node:test";
import { readGlyphs, readWidths } from "./gen.mjs";
import { pixelOutlines } from "./pixels.mjs";

test("one pixel is one square", () => {
  assert.deepEqual(pixelOutlines(1, 1, () => true), [[[0, 0], [1, 0], [1, 1], [0, 1]]]);
});

test("a filled block is one outline, its inner edges gone", () => {
  const loops = pixelOutlines(3, 2, () => true);
  assert.equal(loops.length, 1);
  assert.deepEqual(loops[0], [[0, 0], [3, 0], [3, 2], [0, 2]]);
});

test("a ring has a hole wound the other way", () => {
  const loops = pixelOutlines(3, 3, (x, y) => !(x === 1 && y === 1));
  assert.equal(loops.length, 2);
  const area = (l) => l.reduce((s, [x, y], i) => { const [u, v] = l[(i + 1) % l.length]; return s + x * v - u * y; }, 0) / 2;
  assert.equal(Math.sign(area(loops[0])), -Math.sign(area(loops[1])));
});

test("gfx.c's glyphs read as seven rows, boxes left out", () => {
  const glyphs = readGlyphs(readFileSync(new URL("../../core/gfx/src/gfx.c", import.meta.url), "utf8"));
  assert.deepEqual(glyphs.get("0"), [0x0c, 0x12, 0x16, 0x1a, 0x12, 0x12, 0x0c]);
  assert.ok(glyphs.has("'") && glyphs.has(" ") && glyphs.has("Z"));
  assert.ok(!glyphs.has("@"));
});

test("gfx.c's widths: proportional, each glyph's to its rightmost lit column (a space 3)", () => {
  const source = readFileSync(new URL("../../core/gfx/src/gfx.c", import.meta.url), "utf8");
  const glyphs = readGlyphs(source), widths = readWidths(source);
  assert.equal(widths.get("I"), 1);
  assert.equal(widths.get("M"), 5);
  assert.equal(widths.get(" "), 3);
  for (const [ch, rows] of glyphs) {
    if (ch === " ") continue;
    const bits = rows.reduce((a, r) => a | r, 0);
    assert.equal(widths.get(ch), 5 - Math.log2(bits & -bits), `'${ch}'`);
  }
});
