# Memory on the unit

What lives where, why, and how much room is left. The policy: [ADR 0013](https://github.com/Spittal/JimOS/issues/13). `check.sh`
prints the L1 banks' room after every build (`tools/check_l1.py`) and fails when one has under 256 bytes free.

## The kinds

| | What | Size | Speed |
|---|---|---|---|
| L1 code | instructions the audio path runs | 48 KB | one cycle |
| L1 data | banks A, A2, B, B2 | 4 x 16 KB | one cycle, about ten times SDRAM |
| SDRAM | everything else; modules' big memory | 64 MB | slow, shared with the screen's video DMA (E103); cached through L1 A2 (E156) |
| NAND | storage: files ([ADR 0011](https://github.com/Spittal/JimOS/issues/11)) | 512 MB | not memory |

## L1 (E156: the data cache on; the room as of 2026-12-11, E375)

| Bank | Holds | Free |
|---|---|---|
| code | the core's audio path, the isolated modules' calls, interrupts, DSP kernels, the display list, the cache set-up and the data CPLB miss handler (no module's code) | 9.9 KB |
| A | `.data`, `.bss`: audio rings and scratch, the audio path's state (the graph, the queue, its buffers: `audio.c`), diagnostics, **fast region A (1.875 KB, E326)** | 0.5 KB |
| A2 | **the data cache** (16 KB, write-through, over SDRAM): nothing may be placed here (op1.ld asserts it) | |
| B | the DSP tables (sine, filter, the oscillators' step), the font, audio buffers (the render's; the USB out's eight streams, a chunk long: 2 KB, E442), **fast region B (5 KB)** | 0.7 KB |
| B2 | the screen's strip buffer | 0.4 KB |

The core's main-loop state (the UI kit's record, the shell's) is in SDRAM, cached. The fast regions (6.9 KB) are
module memory, given to the core by the platform:

| Share | Bytes | For |
|---|---|---|
| multitrack | 5568 | no region fits it now: the tape's state is in cached SDRAM (it costs what it did in L1, E156) |
| synth's source | 1792 | a synth linked in or trusted that fits: belt (1764), the sampler (1592, E161). An isolated one's state is in its own page of SDRAM, cached, whatever its size: Gears and Sink, with 128 bytes a voice of oscillator tail, are over this (E469, E470). Those: each 120 bytes more since the envelope is a curve the voices hold ready to play (E292), and 112 more for the notes' own expression (E326) |
| drum's source | 1216 | drumsynth (1184: each voice's dynamic envelope, E163), drumsampler (under it: its drawing data in bulk, E162) |
| mixer | 768 | mixer (748) |
| shared | about 3.5 KB | the tape's tracks for the mixer, effects, sequencers, modulators, the clock, the recorder |

A state in big memory is no longer "slow" in the old sense: what `process()` reads every sample stays in the cache
while it is used. L1 is still faster when the cache is busy (a sampler streaming its sample through it).

## Big memory (SDRAM)

| Region | Size | Holds |
|---|---|---|
| after the code | 24 MB | 0x00400000-0x01BFFFFF: the multitrack's share, which an isolated tape is lent whole (the tape asks 40 MB, gets 24: about 35 s of eight tracks). It began at 1 MB, 27 MB, until E414; the 3 MB below 4 MB was never lent (only whole 4 MB pages without the core's code are, E286), so module code has it now |
| the isolation arena's second page | 4 MB | 0x01C00000-0x01FFFFFF (E235, ADR 0019): four of the six 1 MB pages, or one 4 MB bulk, for isolated modules; the bulk ends below it (bulk.h, op1.ld). Given back, the tape has 31 MB again and isolated modules two 1 MB pages (E255: the owner's trade) |
| `.slow` | 16.4 MB | in this order (op1.ld sorts it, E286): the storage's index and write queue (ADR 0011, 4.5 MB); shared (5.44 MB in one piece): samplers (1 MB), drum samplers (2 MB), the library (2 MB), delays, reverbs, Gears' screen (85 KB, E157); the album's share, its last 6 MB (0x03600000-0x03C00000), so the 4 MB page at 0x03800000 is whole inside it: an isolated recorder's ring |
| the isolation arena | 4 MB | SDRAM's last 4 MB, 0x03C00000 (ADR 0019): isolated module files' own memory (253 pages of 4 KB for states, small bulks and static data, two guards; two 1 MB pages), the main loop's context (1 MB: its 256 KB user stack, its exchange and the draw window, E234, E331) and the audio path's context page (its 1248-byte user stack and its exchange). `.slow` ends below it and is 4 MB smaller for it (os_main.c; op1.ld asserts it): the shared part (samplers, the library, delays, reverbs) has 4 MB less; the tape (31 MB) and the album (6 MB) get what they got (E223) |
| `.disk` | 3 MB | disk mode's (E159): the volume's FATs and root, the cluster map, the snapshot, the spool's open segment |
| module code | 3.5 MB | from the image's code's end (0x7F120) to 4 MB: every module file's code and constants (ADR 0018); the bundled set's 41 take under 483 KB, which leaves 3 MB for anyone else's (E414; 528 KB to 1 MB before) |
| `.persist` | 4 MB page | 0x02400000, **uncached** (cache.c): what outlives a RAM run (the hand-off record, both frames, the video's descriptor, the log, the crash record), then USB audio's ring (E442: the render writes it, a USB DMA reads it). The core's page below it (0x02000000: `.data` past L1, `.sdram`, `.sdram_bss`, `.sdram_rodata`) is **write-back** (E171), which allocates a line on a write too (PRM rev 2.2 p6-35); every other SDRAM page is write-through |
| `.sdram_rodata.seed` | 421 KB | the bundled set's payload (0x02000000-0x020694DC), seeded into the modules folder (ADR 0018); none in `jimos-os-empty` |

## An isolated module's memory (ADR 0019; E252, E254, E267)

A module file without privileges writes only its own memory, and the processor fences memory in pages of 1 KB, 4 KB,
1 MB or 4 MB (PRM rev 2.2 p6-54). So its memory is pages of the isolation arena, taken when a state or a bulk needs
one and given back when nothing in it is in use. A module that is loaded but placed nowhere holds none.

| It needs | It gets | In the arena |
|---|---|---|
| up to 4 KB (a state; several share a page) | a 4 KB page | 255 in all |
| 4 to 16 KB (an analyser's ring: eq, fwfft) | 2 to 4 small pages in a row | the same 255 |
| its static data, up to 64 KB (`.data`, `.bss`) | up to 16 small pages in a row | the same 255 |
| 16 KB to 1.5 MB | a 1 MB page (a bulk over 1 MB gets 1 MB of it) | six |
| more than 1.5 MB | the second arena page whole, 4 MB | one, instead of four of the six |
| any of these with none free | less, if it is a bulk: up to 64 KB in small pages, else 4 KB | |

- **Six pieces a module** (`JIM_ISOLATE_PAGES`), **128 modules** isolated at once (`JIM_ISOLATED_MAX`).
- **Two windows.** A call reaches two of its module's pages without cost, the two last touched: its state and its
  bulk. Each further page a call touches is a miss, about 170 cycles (E267). Small pages in a row are a page each:
  eq's 12 KB there costs nothing the meter shows; the reverb's 59 KB would cost it 23 % more (measured), which is why
  a need over 16 KB takes a 1 MB page while one is free.
- **Static data** is one copy for every place of the module, in its own memory when isolated, in its file's block
  when privileged (E254).
- **The bundled set** has eleven modules that ask for big memory (belt, delay, drumsampler, eq, fabric, fwfft, halo,
  library, moon, reverb, sampler). Run isolated, nine of them want a 1 MB page (eq and fwfft take small pages), and
  six can have one at a time. It binds every isolated module, and since E276 most of the bundled set runs isolated.
- **A utility's state** (up to 4 KB) is a small page taken when its page opens and given back when it closes (E288).
- **Not built** (E267): cutting a 1 MB page into 4 KB pages when the 255 run out. The miss handler finds a page by
  its module, not by where it lies, so only the allocator would change. No set has come near 255 yet.

## Memory lent to an isolated module (E286)

A role's big share (the multitrack's, the album's) is too big for the arena. An isolated module holding the role is
lent it where it is (`jim_isolate_lend`, the platform's `lend`):

- Only whole 4 MB pages, and only pages with nothing of the core's in them: between 4 MB and the arena's second
  page, or between 0x03400000 and the arena. The core's write-back page, `.persist`, the code and the arena are
  never lent.
- The pages are the rotation's (data CPLB entries 2-9), which every call already reads through. While a call of
  that module is the one being made they are user-writable (CPLB_USER_WR, PRM rev 2.2 Figure 6-24 p6-63); for any
  other module's call they are not. No entry is added.
- A call's data CPLBs: its context page (13), two of its own pages (14, 15), and the rotation for what it is lent.
  The tape's 24 MB is six 4 MB pages of the rotation's ten; the recorder's ring is one; the mixer is lent nothing.
- On the unit an isolated tape has 24 MB (27 privileged) and an isolated recorder's ring 4 MB (6 privileged).

## The contract for modules (the module ABI, ADR 0013)

What a module may assume about its memory, and what it must not. `jim/module.h` says the same at each field;
`tests/support/moved.c` checks a module against it: `jimos module build` runs it for any module, and in the tree it
is each module's test `moved_<dir>`.

**What you ask for**
- `state_size` and `state_align` (at most 32): your state, everything `process()` reads every sample. Keep it small:
  the role shares are sized for the in-tree modules (synth source 1792 bytes, drum source 1216, mixer 768, multitrack
  5568); past your role's share, your state runs from SDRAM (the log says so) and costs more on the audio path.
- `bulk_size`: your big memory (samples, delay lines, tracks). You may get less than you ask, or none
  (`config->bulk_bytes`, `config->bulk` null): run with what you get (a shorter tape, a shorter delay).
- Never allocate. There is no heap; what you asked for is all you have.

**What you get**
- Your state cleared to zero before `init()`; your bulk cleared to zero too.
- Where it lives is the core's: by your role (the multitrack, a channel's source, the mixer, the album's recorder) or
  shared with every other module, first come, first served. No module is placed by name.
- `config->audio_scratch` (fast, inside `process()` only, not kept) and `config->idle_scratch` (fast, inside `idle()`
  only, not kept): borrow them for heavy work (an FFT: E101).

**What you must keep to**
- **No pointers into your own state.** The core may move it between `process()` calls, into fast memory once there is
  room (a sound loaded: your state starts in slow memory and is moved within a pass or two). Keep indices or offsets
  instead. Pointers to your bulk, to a service's state and to your scratch are fine. A state that points into itself is
  left where it is, logged, and runs slower.
- **Don't hand your state's address to anyone.** (A service knows who asks by the table it gave you, ADR 0020.)
- **`load()` gets its saved state 8-byte aligned** (E143): read it as your own struct.
- **Your bulk never moves** while you hold it; a module that replaces you at a role with a big share (the multitrack,
  the album) waits for yours to be let go, so your memory is never shared by two of you.

## Where your code lands

- **A module's code and constants never land in L1.** `op1.ld` sends every `libjim_engine_*` library's code and
  read-only data to SDRAM by wildcard, modules to come included; a module from disk (M8) is loaded into SDRAM. A
  module's only L1 is its state, given by the core (the contract above).
- **The core's and the platform's files land in L1 by default** (their code in L1 code, their constants in bank B)
  unless `op1.ld` lists them for SDRAM (`.text_sdram`, `.sdram_rodata`). So a new core file takes L1 without asking.
  The test: is it read on every sample, or by the audio interrupt every block? Then L1. Once a note, an event, a
  frame or a key: SDRAM, listed in `op1.ld` in the commit that adds it.
- **`check.sh` says what grew**: `L1 grew: B (constants, buffers): +182 bytes since the last check here:
  jim_groove_over +68, ...` (`tools/check_l1.py`, against this worktree's last check). The example is real: the
  groove's tables and its 1.3 KB of code (read once a note) landed in L1 at their merge and left bank B 392 bytes;
  two lines in `op1.ld` moved them (2026-12-05).

## Moving something out of L1

The bank's free bytes are the budget. Before adding to a bank under 1 KB free, move something out: main-loop-only data
goes to SDRAM (`MAIN_LOOP_DATA`, cleared at use: SDRAM isn't zeroed at start), and measure the audio path on the unit.
