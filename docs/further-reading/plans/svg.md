# SVG for JimOS's graphics

> **Note (2026-12-12).** `bench_svg` and `bench_shapes` (the prototype's benchmarks) no longer exist: the path API's benchmark is `bench_path`. The figures below stand as measured then.

**Status:** research and measurements (E158, 2026-12-06, svg lane). Stage 1, the filler and stroker in core/gfx as a
path API (`jim/path.h`), is built (E165, below: "Drawing with paths"); the converter, the art runtime and the rest of
the staged plan are not.

**Asked (the owner):** smooth curves and "stunning visuals", the OP-1's hallmark, and SVG because it's a well-known
format: "Stunning line drawings is such a hallmark of the original OP-1 and SVGs make it easy for mod developers to do
similar things, so beautiful, fast visuals is important to me."


**2026-12-07:** the prototype (`bench/svg/`, `bench_svg`: the parser, the filler it was measured with, the fuzz
harness) is removed; the filler lives on in core/gfx (`jim/path.h`, E165, E168), and the old lines it was compared
with are gone (Gears draws with paths). The prototype is in git history at 762bac4.

## Summary

- **Recommendation: B, convert SVG at build time, with a new anti-aliased path filler and stroker in core/gfx,
  used by SVG art and procedural screens alike.** Artists work in Inkscape or Illustrator and name parts by id. A host
  tool turns the subset into a compact fixed-point scene (about 45 % of the SVG's size here) and a C header of part
  names. The unit only checks and draws it: no XML or number parsing on the unit, so a bad file can't reach a parser.
- **Draw static art once, redraw only what moves.** The portrait test art costs 7.0 M simulator cycles to draw whole
  with the new filler, and 1.9 M with today's lines, but the UI's whole frame is about 1.3 M. Neither way fits a full
  redraw every frame. Toad-like screens keep their still parts in a cached layer in big memory, as Gears already does,
  and draw the moving parts on top: the portrait's mouth and pupils cost 103 K a frame.
- **The exact-area filler looks right where today's lines don't:** filled shapes and small round things, joins, line
  ends. Its mean coverage error is a third to a fifth of today's, and its worst pixel 0.03-0.19 against 0.15-1.0. In
  the simulator it costs 3.7-5.5x today's lines on the test art (2.3-2.6x on a single line or disc) after four rounds
  of tuning (it started at 12-15x), with known steps toward 2x left. The same bits on the host and the Blackfin.
- **Gears stays procedural.** Its teeth are the oscillator's wave, so it can't be a fixed drawing. It can use the new
  filler for fills and joins once that is in core/gfx, where its frame budget allows (the Gears lane's call).

## What the stock files use

The stock OP-1 ships 61 SVG screens at 320 x 160 (Illustrator SVG 1.1). Counts only, from
two survey scripts (`svg_survey.py`, `svg_features.py`: removed with `tools/research/` in E403; in the history) on
`local/firmware-analysis/extracted/content/display/` (no art, ids or coordinates are copied):

| Feature | Count | What a JimOS subset needs |
|---|---|---|
| Elements | line 4178, path 2447, g 2129, polyline 1199, circle 908, rect 581, polygon 246, ellipse 56 | all eight |
| Paint | 87 % of shapes stroke only (8359 of 9618), 10 % fill only, 3 % both | fill and stroke, solid colours |
| Stroke widths | 1.5 px: 6590 of 7730; 2 px: 649; 0.25-3 px the rest | any width; 1.5 px is the common case |
| Caps | square 6064, butt 1844, round 735 | all three |
| Joins | miter (default) 7500, round 1031, bevel 112 | all three, the miter limit |
| Path commands | c 7794, M 2523, h 1604, v 1413, l 1377, z 793, V 537, L 499, s 441, C 406, H 307, S 113 | M L H V C S Z, absolute and relative; no Q, T or arcs at all |
| Busiest screen | 513 curves, 2076 path lines, 599 polyline points, 197 lines, 55 circles (125 KB) | the portrait test art is near its curve count |
| Ids | 3950 (median 31 a screen, at most 456) | parts named for code |
| Rare | display 219 (none 11), clip-path 140 (one file), stroke-dasharray 20, transform 6 (all matrix), opacity 4, use 3 | done at build time, or warned about |
| None | gradients, text, CSS, style attributes, images, entities, rounded rects | not needed |

**How the stock firmware treats them** (docs/research; nothing copied): a parser reads each screen into a retained
tree of nodes, an anti-aliased scanline rasterizer draws it (1.5 px strokes are the house style), and code finds nodes
by id and changes their transform, display or points, then redraws. It redraws the whole frame each time, at about 28.5
fps. Its parser asserts, which halts the unit, on a missing file or id and on some malformed numbers. Its documented
limits include at most 4 decimals, no exponents, and a later `M` in a path taken as a line. Opus measured about 3 M
cycles for a 250-shape page and so caches its static art and draws moving parts on top. Hundekraft parses plugin SVGs
lazily, because parsing them all at boot took 2.4 MB of TE's heap, and a first show costs 5-14 M cycles of parsing.

## The three options

| | A. Parse SVG on the unit | B. Convert at build time | C. Today's procedural drawing |
|---|---|---|---|
| What ships | the .svg file | a compact scene: shapes (40 bytes each), path words (int16, 1/16 px), names | C code |
| Load CPU | 130-160 cycles a byte: the portrait (26.5 KB) 3.45 M | a copy (and a check of the offsets) | none |
| Frame CPU | the same renderer as B | the same renderer as A | today's lines: the cheapest |
| Memory | the text while parsing (26.5 KB) and the scene (11.9 KB), in big memory; pools sized for the worst file | the scene only (11.9 KB), sized exactly at build | none |
| L1 | none: the filler borrows `idle_scratch` (12.8 KB) | the same | none |
| Code (Blackfin, SDRAM) | parser 10.0 KB plus filler 12.1 KB | filler 12.1 KB plus a small checker | shapes.c 4.4 KB |
| Heap | none: fixed pools (the prototype stops with "full") | none | none |
| A bad file | the parser faces every byte on the unit; the prototype survived 20,000 fuzzed files under ASan and UBSan, but it's the biggest attack surface | the host tool rejects it with a message; the unit only bounds-checks offsets and op codes | n/a |
| Authoring | save from Inkscape or Illustrator, copy to the unit | save, `build`; unsupported features are errors with line numbers, at the desk | write C |
| Ids to code | strings looked up at load (115 K cycles for 70 shapes) | a generated header: `ART_TOAD_MOUTH`, checked by the compiler | variables |
| Rich SVG (arcs, matrix transforms, `use`, dashes, Illustrator's `_x5F_` ids) | each costs code and risk on the unit | done on the host, in Python, at no cost to the unit | n/a |
| Modules from disk (M8) | an .svg next to the module, parsed at load | the scene as a section of the module file, checked at load | in the module's code |
| Tests | goldens; the parser fuzzed on the host | goldens; the converter tested on the host | goldens |
| Bit-exact host and Blackfin | yes (measured) | yes (measured: the same hash as A) | yes (E157) |
| Rules (C17, no floats, no heap, no 64-bit) | met, with care: numbers parsed in integers | met; the host tool may use anything | met |
| Animation driven by sound (Gears' teeth) | no: the art is fixed | no | yes |

**Pros and cons, in short.**
- **A** lets a user drop an SVG on the disk and see it, with no build. But the parser and its pools stay on the unit,
  every load costs milliseconds, and every malformed byte meets the parser there. The stock firmware asserts on these.
  The prototype doesn't crash, but proving that for every file is a lasting cost.
- **B** keeps the unit's code small and its input simple. Errors reach the artist at build time, and part names are
  checked by the compiler. Its cost: a build step, which `jimos dev` can run on save.
- **C** is fastest and does what art can't (geometry from sound). But it's slow to author and today's primitives
  have visible limits (below).

## Rendering quality

Today's line (`jim_line`, E157) gives each pixel column a box of the line's width. The prototype is the signed-area
accumulation font rasterizers use: each edge adds its exact signed area to the cells it crosses, and a running sum
along each row gives each pixel's exact coverage. Its stroker turns a stroke into an outline: two offset sides, and
joins (miter, round, bevel) and caps (butt, round, square) as SVG defines them. Fills and strokes then go through the
same filler, so a filled shape is as smooth as a line.

Coverage error against a 16 x 16 supersampled reference, white on black, read back from RGB565 (`bench/svg/host.c
quality`; ink = drawn over true):

| Shape | Today: mean error, worst pixel, ink | New: mean error, worst pixel, ink |
|---|---|---|
| circle r 3, 1.5 px | 0.113, 1.00, 0.88 | 0.037, 0.14, 0.98 |
| circle r 12, 1.5 px | 0.068, 0.86, 0.94 | 0.031, 0.14, 0.98 |
| circle r 48, 1.5 px | 0.061, 0.89, 0.95 | 0.031, 0.19, 0.99 |
| line 0.8 px at 22.5 degrees | 0.061, 0.15, 0.86 | 0.011, 0.03, 0.99 |
| line 1.5 px at 45 degrees | 0.064, 0.49, 0.95 | 0.012, 0.05, 0.98 |
| line 3 px at 45 degrees | 0.058, 1.00, 0.98 | 0.011, 0.04, 0.99 |

Today's worst pixels are at the ends of lines (cut square to the major axis, not to the line) and at joints. Its ink
is 2-14 % light (the width approximation and the ends). The new filler's remaining error is mostly the 5-bit blend
(1/32) and 1/16-px coordinates.

To see it (today left, new right; JimOS's test art, `bench/svg/make_art.py`):

![The portrait, today and new](svg/portrait-today-new.png)
![The eyes, 6x: today's filled pupil is a jagged diamond](svg/eyes-today-new.png)
![The gear's rim with round joins, 6x](svg/gear-today-new.png)

**What suits what.**
- **Long straight strokes, drawn every frame:** today's line is right: half the cost, and its errors are at the ends.
- **Fills of any shape** (faces, pupils, sparkles), **thick strokes, sharp joins, round caps, small circles:** the
  exact filler. Today's polygon isn't anti-aliased at all.
- **Beziers** go through either: both flatten to segments within 0.1 px. The filler is better because its outline
  joins the segments seamlessly, whereas today's segments meet as columns.

## Measurements

Blackfin simulator, `bench/bench_svg.c` (`build/bfin-sim/bench/bench_svg.elf`), cycles. Simulator cycles are an
instruction-level estimate with no cache, SDRAM or stall model (docs/architecture.md). On the unit, drawing has run
4-5x these figures (E151). The UI's share is about 10 %, 1.3 M cycles a frame at 30 fps (bench_shapes.c,
system-budget.md).

**Test art** (JimOS's own, `bench/svg/art/`): a 14-tooth gear (filled, rimmed, hub, spokes: 166 flattened points); 20
circles of 4-40 px radius (1108 points); a portrait in line art (106 shapes, about 480 cubics, 2261 points; 26.5 KB of
SVG).

| | gear | circles | portrait |
|---|---|---|---|
| parse (option A's load) | 257 K | 348 K | 3.45 M (130 a byte) |
| scene in memory | 921 bytes | 2.2 KB | 11.9 KB |
| flattening alone | 35 K | 283 K | 575 K |
| new filler, whole screen (idle() into big memory) | 1.87 M | 5.98 M | 6.96 M |
| the same, 100 KB of cells (each shape in one band) | 1.38 M | 4.84 M | 6.72 M |
| new filler, 8 strips of 20 rows (draw()) | 2.23 M | 9.36 M | 9.81 M |
| today's lines, whole screen | 338 K | 1.27 M | 1.87 M |
| today's lines, 8 strips | 529 K | 2.33 M | 2.70 M |
| new over today, whole screen | 5.5x | 4.7x | 3.7x |

| Parts, the portrait | Cycles |
|---|---|
| option B's scene (from constants), whole screen | 6.96 M, the same hash as parsed |
| 70 hair strands found by id and turned, boxes recomputed | 115 K |
| the hair alone redrawn | 4.62 M |
| the mouth and both pupils alone (a Toad frame's moving part) | 103 K (today's lines: 38 K) |

| Primitives | Today | New |
|---|---|---|
| a line 100 px, 1.5 px, 11 degrees | 20.4 K | 46.5 K |
| a 2-px segment, a call | 958 (E157) | 7.9 K |
| a disc r 12, filled | 26.1 K (not anti-aliased) | 67.7 K |
| a division (C's `/`) / a multiply | 211 / 7 | |

**How the filler got here.** Each step was profiled with the simulator's instruction trace:

| Version | Portrait | What changed |
|---|---|---|
| 1 | 21.9 M | a quad per segment, a triangle per join, 4-5 library divisions an edge |
| 2 | 11.5 M | the stroke as an outline; divisions only where needed; arcs by rotation |
| 3 | 8.9 M | a 16-step division with its remainder (GCC called `%` again for `n - q * d`: 48 library divisions for one 2-px segment) |
| 4 | 7.0 M | gentle vertices meet at the miter point (two edges a segment, no join); the sweep skips untouched groups of 8 cells |

What's left, from the last profile of the circles (3.6 M instructions): the stroker 27 % (a square root and two
divisions a segment), the edge walk 41 %, the sweep 22 %. **Not measured, estimated:** a reciprocal-square-root
table with one Newton step, a one-cell fast path inlined into the edge walk, and the Blackfin's DIVS/DIVQ divide
primitive in place of the 16-step loop should bring it to about 2x today's lines. DIVQ is assembly: per AGENTS.md it
needs the Programming Reference read first, and a device measurement.

**For the unit** (estimates from the 4-5x of E151, not measured): the portrait's static layer, drawn once a page,
about 28-35 M cycles (70-90 ms). Parsing it on the unit (A) adds 14-17 M (35-45 ms). The mouth and pupils each frame
are about 0.4-0.5 M (1-1.3 ms, 3-4 % at 30 fps).

## Recommendation

1. **One renderer:** the exact-area filler and the stroker, in core/gfx, for SVG art and for code that draws (Gears,
   future engines). Fixed point, no heap, `idle_scratch` for its cells.
2. **Option B for art:** a host converter for the subset above. It bakes transforms, `use` and dashes, decodes
   Illustrator's ids, and rejects what it can't draw, with a message. It writes a scene for the module and a header
   of part names. No SVG parser on the unit.
3. **A retained scene with a cached static layer** (on the kept screen of [display.md](display.md), once that is
   built: no module then keeps its own copy of the screen)**:** load the scene into big memory and draw its still parts once
   into a layer in `idle()` (as Gears does with its art). Each frame, restore the dirty rectangles from the layer and
   draw the moving parts, found once by id: their transform, visibility, colour, alpha, or a path swapped between
   prepared shapes (a mouth's vowels).
4. **Today's lines stay** for long lines redrawn every frame where cost matters most. Gears keeps its procedural
   drawing; the Gears lane decides where the filler's quality is worth its cost.
5. **Not A, for now.** If a later "drop an SVG on the disk" workflow is wanted, port the converter's checks to C,
   behind the fuzz harness kept in `bench/svg/host.c`.

## A staged plan

Each stage is its lane's, and the first two change files the owner asked to approve.

1. **Done (E165): the filler in core/gfx** (UI kit lane; **asks the owner**: a new core/gfx API, `jim/path.h`): path words, fill
   (nonzero), stroke (width, caps, joins, miter limit), from the prototype with its tests: coverage against a
   reference, joints, clipping, strips equal to whole, fuzzed geometry, goldens bit-exact on the host and the
   Blackfin. Then the three optimizations above, the DIVQ one measured on the unit. `bench_svg` becomes its
   benchmark. *Built: the API, its tests and `bench_path`; not yet: the optimizations, and `bench_svg` still runs
   the prototype's copy.*
2. **The converter** (Tooling lane): `tools/svg2art.py` and the scene format (versioned, checked at load: offsets
   inside the blob, op codes known, counts bounded). Errors and warnings for the artist. `jimos dev` rebuilds art on
   save. The module file format (M8) gets an art section (**asks the owner** if it touches the module ABI).
3. **The art runtime** (UI kit lane): load, bind by generated index, change parts, the cached layer and dirty
   rectangles, theme colours by name (JimOS's own palette, as the theme already has).
4. **Toad's screen** (its engine's lane), drawn in Inkscape: the toad, the water's edge and the legs in the static
   layer; the mouth (prepared shapes per vowel), throat, ripples and flies as parts. It gains contour-line art
   authored by an artist, not coded. A frame's cost is its moving parts: about 0.1-0.3 M simulator cycles by the
   portrait's figures.
5. **Gears** (Gears lane, optional): its top faces filled anti-aliased instead of a stepped polygon under a rim,
   round joins on the teeth. It gains smoother teeth. The cost must fit its redraw, every frame while it turns since
   2eacfae (idle 540 K a drawing in E157): the lane measures before taking it.

**Device checks for the Platform lane** (from E158): `bench_svg`'s portrait drawn whole on the unit, against the
simulator's 6.96 M (the art in SDRAM, the cells in `idle_scratch`); the 16-step division against DIVQ, once written.

## Drawing with paths

Stage 1 (E165): `jim/path.h`, monome norns' screen calls in JimOS's units. A path is built in the caller's words, then
stroked or filled; coordinates are JIM_SUB (1/16 px), angles 1/65536 of a turn clockwise from +x (`JIM_DEG(d)`).

```c
int16_t words[128];
jim_path p;
jim_path_begin(&p, words, 128);                      /* words: 1 an op + 2 a point; 7 a curve */
jim_move(&p, x, y); jim_line_to(&p, x, y);           /* jim_curve_to: a cubic; jim_close */
jim_arc(&p, cx, cy, r, JIM_DEG(135), JIM_DEG(405));  /* clockwise; a1 < a0 anticlockwise (a hole in a fill) */
jim_circle(&p, cx, cy, r); jim_rect_path(&p, x, y, w, h, radius);
jim_style s = JIM_STYLE(JIM_WHITE);                  /* 1.5 px, butt caps, miter joins, opaque */
s.cap = JIM_CAP_ROUND; s.width = 3 * JIM_SUB;        /* caps: butt, round, square; joins: miter, round, bevel */
jim_stroke(c, &p, &s);
jim_fill_path(c, &p, JIM_ORANGE, 96);                /* nonzero; alpha 0..256 */
```

- Every pixel gets its exact share: a 1-px line on a pixel row runs along `y * JIM_SUB + 8`, a fill's edge on a
  pixel boundary is sharp. Widths 1/16 to 16 px. A point further than 1024 px out, or a path out of words, draws
  nothing (`p.bad`).
- Works on a list canvas like every other call (one `L_PATH` call: the style, the box, the words), and gives the same
  pixels whole, in strips and played from a list (`tests/test_gfx_path.c`, which also draws an OP-1-style screen to
  copy from: knobs, a gear, an envelope, a wave).
- Cost (`bench/bench_path.c`, simulator cycles): about 2.2x `jim_line` on a 100-px line; a disc r 12 67 K; a 14-tooth
  gear r 64 outlined 1.2 M whole. Use `jim_line` for long plain lines redrawn every frame, paths for anything round,
  filled, joined or capped.
- The cells are one static 16 KB buffer (SDRAM on the unit, `.sdram_bss`): call from the main loop only.

## Notes

- **Prototype:** `bench/svg/` (`svgp.h`, `raster.c` the filler and stroker, `parse.c` the parser, `host.c` render,
  quality, emit and fuzz, `make_art.py` the test art), `bench/bench_svg.c`. It is a benchmark, not an API: nothing
  in core/ or modules/ uses it.
- **For the UI kit and Gears lanes:** `core/gfx/src/shapes.c` left-shifts negative values (line 253 and others). C17
  leaves that undefined (6.5.7); GCC and Clang shift arithmetically, so the result is right, but UBSan stops on it.
  `x * 16` says the same without the doubt.
- **Licences:** no TE, hundekraft or op1r art or code is in the repo. The survey prints counts only. The research
  notes describe the stock parser's behaviour, and the prototype's parser follows SVG 1.1, not it.
