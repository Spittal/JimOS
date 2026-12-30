#!/usr/bin/env node
// The website's assets made from JimOS's own sources, so the site and the unit share them (ADR 0022):
//   - the JimOS font (core/gfx/src/gfx.c's glyph and width tables) as an OpenType font, a pixel a square, each glyph
//     its own advance (proportional, issue #113), and the widths as JSON for the pages that lay text out;
//   - the palette (core/gfx's JIM_* colours, core/ui's encoder and track colours) as CSS custom properties and JSON;
//   - the logo and the face (tools/gen_logo.py --rows) as SVG;
//   - the keys' marks (core/ui/src/ui.c) and the font's rows, as JSON, for the drawing of the unit, and that drawing (unit.ts) as SVG;
//   - a few of the simulator's golden screens, copied to public/screens/ for the pages that show the unit.
// Output in src/generated/ (git-ignored); every `npm run dev`, `build` and `check` runs this first.
import { execFileSync } from "node:child_process";
import { copyFileSync, mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import opentype from "opentype.js";
import { pixelOutlines } from "./pixels.mjs";

const WEB = join(dirname(fileURLToPath(import.meta.url)), "..");
const ROOT = join(WEB, "..");
const OUT = join(WEB, "src", "generated");
mkdirSync(OUT, { recursive: true });

// ---- the font ----------------------------------------------------------------------------------------------------

/** gfx.c's table: character -> seven rows, bit 4 the leftmost column. A BOX entry is "not in the font". */
export function readGlyphs(source) {
  const glyphs = new Map();
  const entry = /AT\('((?:\\.|[^'\\]))'\)\s*=\s*(BOX|\{([^}]*)\})/g;
  for (const m of source.matchAll(entry)) {
    const ch = m[1].length === 2 ? m[1][1] : m[1];
    if (m[2] === "BOX") continue;
    const rows = m[3].split(",").map((v) => Number(v.trim()));
    if (rows.length !== 7 || rows.some((v) => !Number.isInteger(v) || v < 0 || v > 0x1f)) {
      throw new Error(`gfx.c: glyph '${ch}' isn't seven rows of five bits`);
    }
    glyphs.set(ch, rows);
  }
  return glyphs;
}

/** gfx.c's font_width: each character's width in pixels, ' ' to '_' (a box, 5, for one the font lacks). */
export function readWidths(source) {
  const m = source.match(/font_width\[64\]\s*=\s*\{([^}]*)\}/);
  if (!m) throw new Error("gfx.c: no font_width table");
  const values = m[1].split(",").map((v) => v.trim()).filter(Boolean).map(Number);
  if (values.length !== 64 || values.some((v) => !Number.isInteger(v) || v < 1 || v > 5)) {
    throw new Error("gfx.c: font_width isn't 64 widths of 1 to 5");
  }
  return new Map(values.map((w, i) => [String.fromCharCode(32 + i), w]));
}

const PX = 128; // font units a pixel: 8 pixels an em, so at a font-size of 8n px a pixel is n px
const W = 5, H = 7, BOX_ADVANCE = 6;

function glyphPath(rows) {
  const lit = (x, y) => y >= 0 && y < H && x >= 0 && x < W && ((rows[y] >> (W - 1 - x)) & 1) === 1;
  const path = new opentype.Path();
  for (const loop of pixelOutlines(W, H, lit)) {
    loop.forEach(([x, y], i) => (i ? path.lineTo : path.moveTo).call(path, x * PX, (H - y) * PX));
    path.close();
  }
  return path;
}

function buildFont(glyphs, widths) {
  const list = [new opentype.Glyph({ name: ".notdef", advanceWidth: BOX_ADVANCE * PX, path: new opentype.Path() })];
  for (const [ch, rows] of [...glyphs].sort(([a], [b]) => a.charCodeAt(0) - b.charCodeAt(0))) {
    const code = ch.charCodeAt(0);
    const unicodes = [code];
    if (ch >= "A" && ch <= "Z") unicodes.push(code + 32); // lower case draws as upper case, as on the unit
    list.push(new opentype.Glyph({
      name: ch === " " ? "space" : `uni${code.toString(16).toUpperCase().padStart(4, "0")}`,
      unicode: code,
      unicodes,
      advanceWidth: (widths.get(ch) + 1) * PX, // its width and a column of space, as jim_text
      path: glyphPath(rows),
    }));
  }
  return new opentype.Font({
    familyName: "JimOS 5x7", // the name the pages know it by: 7 high, up to 5 wide
    styleName: "Regular",
    unitsPerEm: 8 * PX,
    ascender: 7 * PX,
    descender: -1 * PX,
    designer: "JimOS contributors",
    license: "MIT",
    glyphs: list,
  });
}

// ---- the palette -------------------------------------------------------------------------------------------------

const expand565 = (v) => [((v >> 11) & 31) * 255 / 31, ((v >> 5) & 63) * 255 / 63, (v & 31) * 255 / 31].map(Math.round);
const hex = (rgb) => "#" + rgb.map((c) => c.toString(16).padStart(2, "0")).join("");

/** A C colour expression from gfx.h or ui.c: JIM_RGB(r, g, b) (its 8-bit source, truer than the 565), 0xNNNN, or a name. */
function colour(expr, named) {
  const rgb = expr.match(/JIM_RGB\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\)/);
  if (rgb) return hex(rgb.slice(1, 4).map(Number));
  const lit = expr.match(/0x([0-9A-Fa-f]{4})u?/);
  if (lit) return hex(expand565(parseInt(lit[1], 16)));
  if (named[expr.trim()]) return named[expr.trim()];
  throw new Error(`palette: can't read the colour ${expr}`);
}

function readPalette(gfxH, uiC) {
  const named = {};
  for (const m of gfxH.matchAll(/#define JIM_([A-Z]+) (0x[0-9A-Fa-f]{4}u)/g)) named[`JIM_${m[1]}`] = colour(m[2], named);
  const table = (fn) => {
    const body = uiC.match(new RegExp(`${fn}\\([^)]*\\)\\s*\\{([\\s\\S]*?)\\n\\}`))?.[1];
    const init = body?.match(/=\s*\{([\s\S]*?)\};/)?.[1];
    if (!init) throw new Error(`ui.c: ${fn}'s table not found`);
    return init.match(/JIM_RGB\([^)]*\)|JIM_[A-Z]+/g).map((e) => colour(e, named));
  };
  return {
    base: Object.fromEntries(Object.entries(named).map(([k, v]) => [k.slice(4).toLowerCase(), v])),
    encoder: table("jim_ui_encoder_colour"),
    track: table("jim_ui_track_colour"),
  };
}

function paletteCss(p) {
  const lines = ["/* Generated by web/scripts/gen.mjs from core/gfx and core/ui: don't edit. */", ":root {"];
  for (const [k, v] of Object.entries(p.base)) lines.push(`  --jim-${k}: ${v};`);
  ["blue", "green", "white", "orange"].forEach((n, i) => lines.push(`  --jim-enc-${n}: ${p.encoder[i]};`));
  p.track.forEach((v, i) => lines.push(`  --jim-track-${i}: ${v};`));
  lines.push("}");
  return lines.join("\n") + "\n";
}

// ---- the logo ----------------------------------------------------------------------------------------------------

function bitmapSvg(rows, title) {
  const h = rows.length, w = Math.max(...rows.map((r) => r.length));
  const lit = (x, y) => rows[y]?.[x] === "#";
  const d = pixelOutlines(w, h, lit).map((loop) => "M" + loop.map(([x, y]) => `${x} ${y}`).join("L") + "Z").join("");
  return `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${w} ${h}" shape-rendering="crispEdges" role="img">` +
    `<title>${title}</title><path fill="currentColor" d="${d}"/></svg>\n`;
}

function logoRows(which) {
  const args = ["-I", join(ROOT, "tools", "gen_logo.py"), "--rows", ...(which ? [which] : [])];
  return execFileSync("python3", args, { encoding: "utf8" }).trim().split("\n");
}

// The screens shown before the registry has its own: each a golden, so it is what the simulator draws today.
const SCREENS = {
  "gears.png": "modules/gears/tests/ui/golden/gears-playing.png",
  "fabric.png": "modules/fabric/tests/ui/golden/fabric-braid.png",
  "synth.png": "tests/ui/golden/shell-start.png",
  "sounds.png": "tests/ui/golden/sounds-browser.png",
  "settings.png": "tests/ui/golden/settings.png",
  "modulators.png": "tests/ui/golden/m5-modulators.png",
  "help.png": "tests/ui/golden/shell-synth-help.png", // the front page's user experience
  // One module of each type, for the front page's list of types (src/home/Features.astro).
  "types/synth.png": "modules/gears/tests/ui/golden/gears-playing.png",
  "types/drum.png": "modules/drumsynth/tests/ui/golden/drumsynth-kick.png",
  "types/synth-expression.png": "modules/playstyle/tests/ui/golden/expression-mode.png",
  "types/drum-expression.png": "modules/drumstyle/tests/ui/golden/drum-env-shaped.png",
  "types/note.png": "modules/chord/tests/ui/golden/chord.png",
  "types/effect.png": "modules/moon/tests/ui/golden/moon-echoes.png",
  "types/modulator.png": "modules/lfo/tests/ui/golden/lfo-free.png",
  "types/input.png": "modules/input_radio/tests/ui/golden/radio-tuned.png",
  "types/mixer.png": "modules/mixer/tests/ui/golden/mixer-stereo.png",
  "types/tape.png": "modules/tape/tests/ui/golden/tape-features.png",
  "types/recorder.png": "modules/recorder/tests/ui/golden/album-recorded.png",
  "types/clock.png": "modules/metronome/tests/ui/golden/groove-accent-playing.png",
  "types/utility.png": "modules/stack/tests/ui/golden/stack-all.png",
};

// ---- the keys' marks --------------------------------------------------------------------------------------------

/** core/ui/src/ui.c's key marks (E104): name -> { glyph } (a character of the font) or { rows, width } (7 rows of
 * `width` bits, the top bit the leftmost), and the colour each is drawn in (0 white, 1 green, 2 orange, 3 red, 4 blue). */
export function readMarks(source) {
  const marks = {};
  const entry = /\[JIM_UI_KEY_(\w+)\] = \{ "[^"]*", (?:'(.)'|0), \{ ([^}]*) \}, (\d), (\d+) \}/g;
  for (const m of source.matchAll(entry)) {
    if (m[1] === "NONE") continue;
    marks[m[1]] = m[2] !== undefined
      ? { glyph: m[2], colour: Number(m[4]) }
      : { rows: m[3].split(",").map((v) => Number(v.trim())), width: Number(m[5]) || 5, colour: Number(m[4]) };
  }
  if (!marks.SYNTH || !marks.T1) throw new Error("ui.c: the key marks' table wasn't read");
  return marks;
}

/** The key marks and the font, for the drawing of the unit (unit.ts draws each key's legend with them). */
export function writeKeyMarks() {
  const gfx = readFileSync(join(ROOT, "core", "gfx", "src", "gfx.c"), "utf8");
  const glyphs = readGlyphs(gfx), widths = readWidths(gfx);
  const marks = readMarks(readFileSync(join(ROOT, "core", "ui", "src", "ui.c"), "utf8"));
  writeFileSync(join(OUT, "key-marks.json"),
    JSON.stringify({ marks, glyphs: Object.fromEntries(glyphs), widths: Object.fromEntries(widths) }) + "\n");
}

// ---- main --------------------------------------------------------------------------------------------------------

if (import.meta.url === `file://${process.argv[1]}`) {
  const gfx = readFileSync(join(ROOT, "core", "gfx", "src", "gfx.c"), "utf8");
  const glyphs = readGlyphs(gfx);
  writeFileSync(join(OUT, "jimos-5x7.otf"), Buffer.from(buildFont(glyphs, readWidths(gfx)).toArrayBuffer()));
  const palette = readPalette(
    readFileSync(join(ROOT, "core", "gfx", "include", "jim", "gfx.h"), "utf8"),
    readFileSync(join(ROOT, "core", "ui", "src", "ui.c"), "utf8"),
  );
  writeFileSync(join(OUT, "palette.css"), paletteCss(palette));
  writeFileSync(join(OUT, "palette.json"), JSON.stringify(palette, null, 2) + "\n");
  writeFileSync(join(OUT, "logo.svg"), bitmapSvg(logoRows(), "JimOS"));
  writeFileSync(join(OUT, "face.svg"), bitmapSvg(logoRows("face"), "JimOS"));
  writeKeyMarks();
  const { unitSvg } = await import("./unit.ts"); // reads the palette and the marks just written
  writeFileSync(join(OUT, "unit.svg"), unitSvg());
  mkdirSync(join(WEB, "public", "screens", "types"), { recursive: true });
  for (const [name, from] of Object.entries(SCREENS)) copyFileSync(join(ROOT, from), join(WEB, "public", "screens", name));
  console.log(`gen: font (${glyphs.size} glyphs), palette, logo -> src/generated/`);
}

export { readPalette };
