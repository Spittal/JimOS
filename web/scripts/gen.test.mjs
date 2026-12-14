import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { test } from "node:test";
import { readGlyphs } from "./gen.mjs";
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
  assert.deepEqual(glyphs.get("0"), [0x0e, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0e]);
  assert.ok(glyphs.has("'") && glyphs.has(" ") && glyphs.has("Z"));
  assert.ok(!glyphs.has("@"));
});
