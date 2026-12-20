import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { test } from "node:test";
import { OUT, unitShapesC } from "../../scripts/gen-unit.mjs";
import { SHAPES } from "./unit.ts";

test("the stage's table is what unit.ts draws (node web/scripts/gen-unit.mjs)", () => {
  assert.equal(readFileSync(OUT, "utf8"), unitShapesC());
});

test("every control is a key or encoder of jim/input.h, and every one of them is drawn once", () => {
  const source = readFileSync(new URL("../../../core/hal/src/input.c", import.meta.url), "utf8");
  const table = (name) => [...source.split(name)[1].split("};")[0].matchAll(/"([^"]*)"/g)].map((m) => m[1]).filter(Boolean);
  const want = [...table("key_names[JIM_KEY_NOTE_0]"), ...table("note_names[24]")].sort();
  assert.equal(want.length, 58);
  assert.deepEqual(SHAPES.controls.map((c) => c.name).sort(), want);
});
