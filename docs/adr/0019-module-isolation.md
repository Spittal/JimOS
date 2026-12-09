# ADR 0019: Module files run isolated unless the owner grants them privileges

**Status:** accepted 2026-12-08. The owner chose option B below: "every module runs isolated by default; a module can
be privileged", "manifest asks, owner grants", and on SAFETY.md S10 as rewritten for it: "This is fine". Proposed the
same day (the owner: "Loaded code needs a safety rule ... we should do the work to make sure that these modules are
safe ... I want modules to be super performant"). Built and measured on the unit: E220-E224.

## Context

ADR 0016 makes every module a package; ADR 0018 makes every module a file (none is built into the image), loaded
from the storage's modules folder or over USB. A module file nobody here reviewed would run as the core's code:
supervisor mode, every MMR in reach (the NAND controller, OTP, the I2C and the pins), every byte writable. One bad
pointer would be enough to break either of SAFETY.md's goals, and one bad loop would stop the audio.

The Blackfin has what it takes to fence it (manuals: PRM = Blackfin Programming Reference rev 2.2, HRM = ADSP-BF52x
Hardware Reference rev 1.2):
- **User mode** (PRM ch. 3, pp3-2 to 3-4): the core is in it only while no event is in service (IPEND, bit 4 aside,
  zero; Table 3-1). There, any MMR access (0xFFC00000 up) is an exception (p3-4), and the protected instructions
  (RTI, RTX, RTN, RTE, CLI, STI, RAISE, IDLE; p16-3) are EXCAUSE 0x2E (Table 4-13, pp4-77 to 4-79).
- **CPLBs** (PRM ch. 6): each data entry has a user-read and a user-write bit (DCPLB_DATA, p6-63, Fig. 6-24). A user
  write to a page without CPLB_USER_WR is EXCAUSE 0x23; an access no entry covers is 0x26; DCPLB_STATUS and
  DCPLB_FAULT_ADDR (pp6-67, 6-69) say which access. Entries must never overlap (0x27).
- **The core timer** (HRM ch. 11): TCOUNT counts core clocks down and interrupts at IVG6 (IVTMR), which nothing else
  uses. It is the budget.
- **Entering user mode** is an RTI from the last level in service (p4-50). **Getting back** is an event: an exception
  (EXCPT, a fault) or an interrupt; a level is rebuilt with RAISE (p4-82). EXCPT n is a service exception: RETX is
  the next instruction (p4-49), so a call can go on after one.
- **CYCLES** is writable in user mode (p21-29).

## Decision

**Option B.** Every module file runs **isolated** by default. A module can be **privileged**: then it runs exactly as
JimOS's own code does (direct calls, memory by role, no isolation cost). "Privileged" is the word everywhere, never
"trusted".

**Manifest asks, owner grants.** `module.json` may carry `"privileged": true` (ADR 0016's table; the `.jmod` header's
requests word, bytes 120-123, bit 0). It takes effect only when the owner grants it, by `jimos module install FILE
--privileged`, `jimos module grant ID` (`revoke ID` takes it back), or a yes on the unit the first time a module asking
for them loads (a pop-up as delete's: orange grants, blue or any other key keeps it isolated, no answer in 30 s is a
no; a file declined isn't asked again until it changes). JimOS's default set ships granted: the seeder grants each file
it writes or finds the same (`seed_grant`, modules.c). A grant is a module's id **and its file's CRC-32**, kept in the
storage's `system/privileged` ("<crc> <id>" a line, core/os/src/privilege.c), read at start and whenever the storage
changes: a module whose grant came or went loads again at once. A replaced file has none until granted again.

### The isolated call

1. **Where isolation wraps a call.** Only at the loader's entry points (`core/os/src/modules.h`:
   `jim_module_call_process`, `_draw`, `_visual`, `_init`, ... one test a call, `JIM_MODULE_ISOLATED(m)`, false
   unless an isolated module is loaded). The core's seam is `jim/isolate.h` (`core/os/src/isolate.c`); the platform
   gives `jim_isolation_ops` (`platform/op1/src/isolate_ops.c`); without them (the simulator, the host) an isolated
   module's calls are made directly, its memory the core's, and its exchanges copied as on the unit so they're tested.
2. **The mechanism** (`platform/op1/src/isolate_entry.S`, `isolate.c`): `jim_op1_ucall` checks the levels in service,
   saves them, arms the timer with the budget (400 000 cycles from the audio path, 40 M from the main loop), masks
   everything but IVTMR and the way back, keeps the user SP of any call it preempts (E222), and RTIs into the module.
   A return is a stub's EXCPT 15, a fault any other exception taken in user mode, an overrun the timer; each records
   why, repairs CYCLES and RAISEs the levels back. A call's frame is static, one a level (the audio path's in L1, the
   main loop's in SDRAM), off the caller's stack.
3. **Memory** (E235). The **isolation arena** is two 4 MB pages: SDRAM's last 4 MB (0x03C00000; `.slow` ends below
   it, op1.ld asserts it) and 0x01C00000, the 4 MB above the bulk (bulk.h: 27 MB, was 31; docs/memory.md). The
   first's MB 0 in 4 KB pages: page 0 the audio path's context (its exchange, then a 1 KB user stack), pages 1-255
   small homes and bulks; its MB 1 the **draw window** (below) and, in its last 4 KB, the main loop's context (1.5 KB
   stack); its MB 2-3 and the second page's MB 0-3: six 1 MB pages for big homes and bulks, or the second page whole
   for a bulk over 1 MB. A module's **home** holds its states (a 4 KB page when four places' fit, else a 1 MB page);
   its **bulk** as asked, in the smallest page that holds it (inside a big home if both fit; else 4 KB, 1 MB, or 4 MB;
   less if none is free, as ADR 0013 allows). Up to 32 modules isolated at once (`JIM_ISOLATED_MAX`). DCPLB pages are
   1 KB, 4 KB, 1 MB or 4 MB, aligned to their size, and never overlap (PRM rev 2.2 p6-53, p6-63; EXCAUSE 0x27).
   Entries 13-15 are the call's windows (the context page, the home, the bulk), write-back; entry 12 the core's own
   1 KB view of the arena. The windows stay after a call: the next call of the same module puts in none (E222); the
   core's exchange is reached through them, put in before it writes there (E236). **State in L1 isn't possible:**
   entry 0 is one locked 4 MB page over both L1 data banks and the scratchpad (the supervisor stack), and a window
   inside it would overlap it; splitting entry 0 into pages around a window would take about seven more entries out of
   the ten the miss handler rotates through. The next best is what this is: write-back cached SDRAM.
4. **The exchange.** What the module may write, it is handed in the call's context page: `process()`'s outputs (and
   its inputs when in place), `show()`'s text, `save()`'s bytes, `notes()`, ...; the core copies them back, checked
   (lengths, ranges). The descriptor's pointers are checked to lie in the module's block at load.
5. **Requests.** `config.post` puts a request in the call's queue (in the exchange); the core posts them after the
   call, and the reducer decides, as for any module (principle 6).
6. **Drawing** (E234). `draw()` and `visual()` run the UI kit's own code in the module's user mode. The kit writes,
   besides the canvas, only working state reached through core-owned pointers (`path.c`'s shape, halves, band and
   cells; `ui.c`'s record), which the core points into the **draw window** for the call (`jim/gfx_work.h`,
   `jim/ui_work.h`). The module's canvas is a list canvas there (its list begins with a clip to its area). For that
   call only, entry 13 is the window's whole MB, user-writable; around it the same MB without user writes, so the
   core's work there takes one entry. The kit calls no module code and reaches no hardware. Once the call is back,
   the core copies the list into the frame's and checks the copy where the module can't reach it
   (`jim_list_join`, `jim_list_check`: every call's kind and length, every clip, fill and image clamped to the
   module's area, every text ended in its call, every path's words checked and its box rewritten, every image's
   pixels readable memory, never an MMR); in a strip (the frame's list overflowed) the list is checked in the window
   and played. A list the library can't have written marks the module dead. **The worst a module can do on screen
   is draw anything inside its own area, for a frame.**
7. **A fault, an overrun or a bad list** marks the module dead: never entered again (an effect passes its input,
   a source is silent). The main loop names it in the log and on screen ("chef stopped: wrote outside its memory
   (...) at ..., unloaded; the rest plays on") and the loader unloads it.
8. **What an isolated module can't be yet:** a tape, a mixer, a recorder or a utility, or have the tracks, album or
   live-load flags (their core interfaces hand it pointers into the core's state). The loader refuses it, saying it
   needs privileges and why.
9. **A pushed copy, privileged** (E237). `jimos module push MODULE --privileged` (request 15's value 0x7E58, a
   developer command from the owner's computer: SAFETY.md S5) loads that copy privileged: the owner's grant for it
   alone, said in the log ("privileged: the owner's grant for this pushed copy"). Nothing is written to the grants;
   power-off or the next push forgets it.

### The exports, isolated

Every export works isolated (E234): an isolated module links against the same table as a privileged one. Pure
functions run as they are; the UI kit and the drawing library run as they are too, writing only the draw window.
Services that write the core's state are requests (post); none writes an MMR for a module. (E221-E224's gates,
`isolated.def`'s substitutes and denials, are gone.)

Drawing: a **window and a checked list** rather than a gate a call. The gates cost 2 400-3 300 cycles each and left
most of the kit (blocks, lists, help, columns) denied; the list is checked once a call, every structure in it
validated before it is played, and the whole kit is the module's.

## Costs (the unit; core clock 400 MHz; one block of 128 frames = 1.16 M cycles; 1 per mille = 1 160 cycles a block)

| What | Cycles |
|---|---|
| an empty callback, isolated, from the audio path | 729-976 min (E222; varies with the image's layout) |
| the same, called directly | 1 |
| an empty callback, isolated, from the main loop | 631-632 (E236) |
| a gain over 128 frames, isolated / direct, min (E236's image) | 1 460-2 950 / 780-880 |
| a draw() with nothing in it, isolated: the window, the check, the join (E236) | 4 000 |
| a draw() of 20 fills, texts and strokes (61 list calls), isolated / direct, min (E236) | 167 500 / 138 700 |
| the FM page drawn (input_radio's `visual`), frame mean: isolated / privileged (E236) | 577-583 us / 442-448 us |
| input_radio's audio, per mille: isolated / privileged (E236) | 13 / 5 |
| **chef** (FM chords through it), per mille of the audio: isolated / privileged | **136 / 136** (E224) |

A module's own code runs at full speed: the same instructions from the same cache. What costs is getting in and out,
and, for drawing, the list's check and copy (about 20 % on a heavy page). For chef the difference is under the meter's 1 per mille.

## Consequences

- SAFETY.md S10 (accepted 2026-12-08) is the rule; this ADR the design.
- `.slow` is 4 MB smaller (the arena's first page); the bulk is 4 MB smaller (its second, E235): the tape's tracks
  27 MB, about 39 s of its eight tracks (was 45 s).
- `jimos module push --privileged`, `install --privileged | grant | revoke | list | info`
  (tools/jimos_module_loader.py).
- Isolated modules' globals are read-only (writes fault): the ABI already says modules own no memory.

## What it doesn't cover yet

- **Hardware errors** (IVHW: a bus error from a bad address in an allowed page) still go to the crash path. A module
  can't cause one with the CPLBs as they are (its windows are real memory), but this is the next hole to close.
- **DMA.** Nothing DMAs into the arena; a service that started DMA for a module would have to check its target.
- **The instruction side:** a module may jump anywhere readable in user mode, including the core's code; it then
  runs that code in user mode, with the same fences. ICPLB user bits could narrow it to its own code.
- **The kinds** above, until their requests are written.
- **A home over 4 KB takes a 1 MB page** (DCPLB page sizes jump from 4 KB to 1 MB): six such modules at once. Windows
  mapped on demand from a per-call table (the miss handler's) would lift it.
- **Misses left** (E236): an audio-path call that preempts a main-loop call reaches its exchange through entry 12
  (about 26 a second with the FM page on screen; none privileged).
- **Anomaly 05000443** (IFLUSH at a loop's end stalls the core): a static check should refuse IFLUSH in a `.jmod`.
