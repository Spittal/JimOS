# The engine series: Fabric, Toad, Belt, Gears, Collage

> **Note (2026-12-12).** `bench_shapes` no longer exists: the path API's benchmark is `bench_path`. The figures below stand as measured then.

**Status:** design draft, 2026-12-05, from the owner's direction. Gears is built, sound (E154) and screen (E157); the
others are plans and simulated screens. The screens were in `tools/mockups/engines.html` (removed 2026-12-09, the owner; in git history before 7da9093). Each engine animates there, live with
its encoders as sliders and at four settings, in the unit's coordinates with the real bottom bar (and a switch for
the unit's own pixels). Each scene is drawn as polylines through a projection, so it ports to C.

## Why these five

The research (stock engines, the OP-1 guide v2.2 p. 9 and pp. 53–54, the community firmwares listed on
oplug1.dev) shows which kinds of synthesis the stock OP-1 already covers. It covers FM, phase distortion,
waveshaping, a plucked string, a noise engine from the chip's id, a cluster of oscillators and one dual-oscillator
subtractive synth. It has no wavetable, formant or granular engine. JimOS will recreate most stock engines, so this
series fills those gaps and gives Sub and the cluster idea screens of their own.

| JimOS | Synthesis | Stock OP-1 equivalent |
|---|---|---|
| **Fabric** | wavetable | none (Dr. Wave morphs one waveform; it isn't a wavetable) |
| **Toad** | formant (vowels) | none |
| **Belt** | granular | none |
| **Gears** | subtractive (Sub, renamed) | D-Synth, roughly (also the Field's Dimension) |
| **Collage** | oscillator cluster | Cluster |
| Sampler | sample player | sampler (stays utilitarian) |
| ~~Sine~~ | test tone | removed (2026-12-11: it was only ever a test) |

What that means for recreating the stock engines:
- **Gears and Collage overlap D-Synth and Cluster.** Either they *are* our versions of those, or the recreations must
  differ in sound. Recommended: Collage replaces a Cluster recreation; D-Synth is recreated only if Gears can't
  reach its cross-modulated sounds.
- **DNA can't be recreated as it is.** It seeds its noise from the Blackfin's unique id, which lives in OTP. JimOS
  never references OTP (SAFETY.md). A JimOS DNA would need a seed of its own, say one stored with the sound, so
  every unit can play every sound alike.
- **Still uncovered after this series:** additive or resynthesis, physical models beyond the plucked string
  (bowed, blown, struck), organ, chip (SID-like), vocoder. The community firmwares have some of these (oplug1.dev:
  Rings, an mbira, a woodwind, drawbar and chip engines). They're candidates for a second series.
- **Names:** none of the five clashes with a plugin on the first page of oplug1.dev's synth list. Pages 2–3 are
  unchecked.

## The visual language

Taken from the owner's references (community plugins on oplug1.dev for op1r, hundekraft and Opus) and from the stock
engines (String's stacked strings in perspective), and drawn new. No TE art is copied (ADR 0005). No plugin's art is
reused either: hundekraft's and op1r's sources, SVGs included, are GPL-3.0 (their NOTICE), and JimOS is MIT. Only
conventions carry over: the 320 × 160 canvas, strokes of about 0.8–2 px, and brighter tints of the encoder colours
for thin lines.

- **Full screen above the bar.** The art owns rows 0–135. The bottom bar (`jim_ui_bar`: rule at row 136, crumbs,
  load, battery) is always there.
- **Saturated lines on black.** Lines are 1–1.6 px at the unit's scale and anti-aliased, in brighter tints of the
  theme's colours (blue `#5b8dff`, green `#1fe39a`; the theme lets a module override its colours, ui-kit.md). Solid faces are dark grey
  (`#2c2c2c`), as on the references' blocks. Scenery is grey: plates, legs, the ground, the wall.
- **Perspective only where it helps.** Gears is isometric. Belt is almost side on. Fabric, Collage and Toad are
  straight on.
- **Colour says which encoder** (the kit's rule, ui-kit.md: blue first, orange last). Each encoder owns one part of
  the picture, in its colour; anything else is grey, tan or black.
- **No numbers.** Turning an encoder moves its part. The other parts dim to about 30% while it turns (move a slider
  on the page), and a word may appear top left in the encoder's colour when the value has a name (a weave: "twill").
  For exact values the host's simple view is always there (the four bars, `shell-start.png`).
- **The screen listens.** Each engine animates from its own output: a level, and for Fabric a spectrum. The FFT runs in
  `idle()` in `idle_scratch` (ABI 3, E101), never in `process()`.

## Fabric: wavetable


Abstract woven strings, straight on: blue strings hang between two white bars and green ones cross them. Where one
string passes under another it shows a gap. Each table is an arrangement, not a real weave: grid, twist, zigzag,
bands, braid. Each string vibrates with its own band of the voice's spectrum, a standing wave between the bars.

| Encoder | Sound | Picture |
|---|---|---|
| blue | **table** | how the strings lie (grid, twist, zigzag, bands, braid): the blue strings |
| green | **position** in the table (frame scan) | the pattern slides along: the green strings |
| white | **tightness**: bend (phase warp), dull to bright | slack and few strings, or taut and many; the white bars brighten |
| orange | **spread**: unison voices, detuned | an orange second ply beside each blue string |
| shift blue | warp shape | |
| shift green | drift (slow scan) | the weave creeps by itself |
| shift white | fold | |
| shift orange | stereo width | |

**DSP:** band-limited tables with mipmaps (one per octave), frames interpolated, generated by a script like
`tools/gen_tables.py` (original tables, no copied wavetables). Tables live in big memory (`bulk`); a voice's current
two frames are copied into L1 when the position moves. User tables are for later.

## Toad: formant


A toad drawn front on in contour lines, like a portrait (the way hundekraft's LUDWIG draws Beethoven). It has big
eyes with level pupils, the eardrums, the glands behind the eyes, warts and folded legs. It sits in shallow water,
its feet under the surface, and sings with its wide mouth.

| Encoder | Sound | Picture |
|---|---|---|
| blue | **vowel** (u, o, a, e, i) | the mouth opens, widens, rounds, and moves with the sound |
| green | **murk**: breath noise, wider formants | ripples in the shallow water fade in (its surface always shows) |
| white | **buzz**: rough, jittery voices | flies, tiny dots: more of them, darting faster with the sound |
| orange | **size**: all formants shifted (big toad, little toad) | the throat swells, and pulses with the level |
| shift blue | talk: vowels sequenced at a rate | |
| shift green | glide between vowels | |
| shift white | source: pulse, saw, noise | |
| shift orange | vibrato | |

**DSP:** a source (band-limited pulse or saw, or noise) into 3–5 band-pass resonators in parallel
(`jim_svf_step`). A vowel table interpolates F1–F3 and their gains. Size scales every formant frequency. Cheap: a few
filters per voice.

## Belt: granular


A conveyor seen almost side on. A chute far left drops packages (grains) onto the belt, and they ride off the end.
The sample's waveform sits inside the belt's loop between the rollers, with the window being read. Short grains are a
flood: packages pour out, pile up and tumble.

| Encoder | Sound | Picture |
|---|---|---|
| blue | **position** in the sample | the read head and its window on the waveform |
| green | **size**: grain length | how fast packages drop: long grains a trickle, short grains a flood |
| white | **speed**: the scan through the sample (still, forward, back) | the belt and its rollers moving |
| orange | **spray**: random position, pitch, timing | packages scattered, varied (box, flat, tall, tube, envelope), tumbling and bouncing; an orange flash where each one lands |
| shift blue | pitch | |
| shift green | grain shape (window) | |
| shift white | reverse chance | |
| shift orange | stereo spread | |

**DSP:** up to 8–16 grains per voice, read from the sampler's buffer or a recording (6 s, as the sampler). The
buffer is in SDRAM and grains read it at random places, so the cache misses need measuring on the unit before
setting a grain count. The window comes from a table.

## Gears: subtractive (Sub, renamed)

Built: the sound in E154 (Sub removed), the screen in E157 (`modules/gears/screen.c`).

A clock movement floating on black, isometric, its gears extruded with dark grey sides. Every gear's teeth are the
oscillator's wave. The gears turn with the sound, as loud as the voices are.

| Encoder | Sound | Picture |
|---|---|---|
| blue | **cutoff** | how many gears the driver turns (1-6) |
| green | **resonance** | rings round the last gear |
| white | **shape**: sine, saw, square, narrow pulse | the driver; every gear's teeth the wave's profile; a whole wave named top left |
| orange | **sub** oscillator | a big ring under the movement |
| shift blue | **grind**: backlash, the slack between teeth | a ring round the driver's hub; sparks where teeth meet |
| shift green | grind after the filter | named top left ("grind after filter") |
| shift white | filter envelope | |
| shift orange | detune | the train pulled out of line; a ghost of the driver, slipped round and lifted |

The encoders as the owner set them (2026-12-06): the filter first. The first table (shape, cutoff, detune, grind)
was the build's until then.

**DSP:** E154. **Drawing:** E157: the art drawn once a frame into 85 KB of big memory in `idle()`, copied into each
strip by `draw()`; motion at 15 frames a second.

## Collage: oscillator cluster


Polaroid portraits, straight on, the group always centred. Each photo is one oscillator, a person drawn in a few
white lines: beanie, bun, afro, cap, bob, bald with a beard, mullet, bucket hat. The people move with the sound.

| Encoder | Sound | Picture |
|---|---|---|
| blue | **count**: 1–8 oscillators | how many photos: their frames |
| green | **spread**: detune between them | piled up (unison) or hung far apart; green yarn between them |
| white | **moves**: each oscillator's wave | how the people move: nod, sway, headbang, spin |
| orange | **energy**: drift and wobble per oscillator | how hard they move: orange motion marks |
| shift blue | stereo width | |
| shift green | chord: unison, octaves, fifths, triad | |
| shift white | brightness | |
| shift orange | drift rate | |

**DSP:** N band-limited oscillators per voice, each with its own slow random drift. The cost is count times
polyphony, so the host's voice budget must cap polyphony when the count is high.

## What the unit needs to draw these

core/gfx drew only rectangles and text. These screens need:
- anti-aliased lines with a width and polylines (built, E157: `jim_line`, `jim_polyline`), and a dashed variant;
- polygon fill (concave: the toad, the gear walls), to black out what is behind (built, E157: `jim_polygon`);
- ellipses and arcs as polylines;
- projection helpers in fixed point (the unit has no FPU): isometric and an oblique;
- frames on demand (the kit's frame clock), with the scene dimmed while one encoder turns.

**Cost.** Measured for Gears (E157, simulator): 540,000 cycles to draw its art with eight notes held, drawn every
other frame while only the motion changes. A segment costs about 500 cycles to set up, a column of line about 200,
so count segments: a scene of a few hundred is affordable, thousands aren't. The estimate made before: E10 measured a Wu anti-aliased line at 35.5 cycles per pixel touched
(simulator, L1 tile). Fabric at its tightest draws 30 blue strings and about 45 green ones across the screen, the parts
on top with a black halo: roughly 25,000 pixels, about 0.9 M cycles a frame, near 7% of the CPU at 30 fps. That's within the UI's ~10% (system-budget.md) but
not by much.
- The scene is drawn once per 32 × 32 tile (E87), so primitives must be sorted into tiles first, or each one gets
  clipped fifty times.
- These screens are the first test of the kit's "budgets, not bans": they need a benchmark in `bench/` before any
  of them ships.

## Mockups now, the simulator next

The mockups are HTML because the simulator can't draw any of this yet. Lines, fills and projections have to exist in
core/gfx first. That work is the first step of building any of these engines, and it's not worth starting while the
look is still moving. When the owner settles a look:
1. Add the primitives above to core/gfx, in fixed point, with tests and a benchmark: done (E157, `bench_shapes`).
2. Port one scene, Gears, as its `draw()`, with goldens in `tests/ui/`: done (E157, `tests/ui/gears.jss`).
3. Measure it on the unit, then build the other engines.

## Open questions for the owner

- **The simple view:** how does it come up? Options: an encoder click (but the blue click means "back" and the
  orange click "enter"), shift + T1, or a setting.
- **Belt's source:** the sampler's current sample, its own recording (the mic key), or both?
- **Toad's size:** should the throat also scale the whole toad, or stay as the throat only?
- **Collage's faces:** a fixed cast of eight, or more people chosen from a list?
