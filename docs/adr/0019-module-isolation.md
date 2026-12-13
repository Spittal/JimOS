# ADR 0019: Module files run isolated unless their manifest says privileged

**Status:** accepted 2026-12-08. The owner chose option B below: "every module runs isolated by default; a module can
be privileged", "manifest asks, owner grants", and on SAFETY.md S10 as rewritten for it: "This is fine". Proposed the
same day (the owner: "Loaded code needs a safety rule ... we should do the work to make sure that these modules are
safe ... I want modules to be super performant"). Built and measured on the unit: E220-E224; hardened: E250-E255,
E267, E268. **Amended 2026-12-09** ("The manifest says, and that is all", below): the owner's grant is gone (E276).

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

**The manifest says, and that is all** (amended 2026-12-09, E276). As first accepted this was "manifest asks, owner
grants": `"privileged": true` took effect only with the owner's grant (`install --privileged`, `jimos module grant`,
a yes on the unit, `push --privileged`), bound to the file's CRC-32 and kept in the storage's `system/privileged`.
The owner removed the grant: "I actually think that privileged should also just be in the manifest. I think it's
totally fine. For the user to read that in a description of the module before they download and install it ... only
request privilege access if you absolutely need to, I think it should be treated just like grants and just be
privileged: true. But [as] in Docker, it should be highly advised against if you don't need it."

- `module.json` may carry `"privileged": true` (ADR 0016's table; the `.jmod` header's requests word, bytes 40-43,
  bit 0). **A file that says so loads privileged, however it arrives** (install, push, a file dropped in `modules/`);
  any other loads isolated. Nothing is asked on the unit and nothing is kept: `system/privileged` is no longer read
  or written (one left on a unit from before stays where it is).
- **It is highly advised against.** Isolated is the default and what a module should ship as. Privileged is for a
  module that can't run isolated yet (point 8 below). What it gives up: a fault in a privileged module restarts the
  unit, where an isolated one is stopped and the rest plays on; and nothing fences it from the hardware (SAFETY.md
  S10).
- **Only the modules that need it say it.** Of JimOS's default set: the tape, the mixer, the recorder and the
  utilities (point 8), and the sample library's page (it reads the samples service at once while drawing, which an
  isolated module can't yet: E276). Every other default module ships and runs isolated.
- **A module that needs it and doesn't say it is refused**, with the reason and the line to add ("a tape's tracks
  are the core's memory"; "it needs "privileged": true in its module.json").
- **The tools say it plainly.** `jimos module install`, `info` and `list` print "privileged: runs outside isolation"
  before anything else about the file, with the author's reason when the manifest gives one (`"privileged_reason"`,
  optional: the owner, "I trust the module developers and the discerning people who install these things").
  `jimos module check` and the build warn, without failing, when a module declares it and its kind could
  run isolated. The stack's second page shows it on the unit.

### The isolated call

1. **Where isolation wraps a call.** Only at the loader's entry points (`core/os/src/modules.h`:
   `jim_module_call_process`, `_draw`, `_visual`, `_init`, ... one test a call, `JIM_MODULE_ISOLATED(m)`, false
   unless an isolated module is loaded). The core's seam is `jim/isolate.h` (`core/os/src/isolate.c`); the platform
   gives `jim_isolation_ops` (`platform/op1/src/isolate_ops.c`); without them (the simulator, the host) an isolated
   module's calls are made directly, its memory the core's, and its exchanges copied as on the unit so they're tested.
2. **The mechanism** (`platform/op1/src/isolate_entry.S`, `isolate.c`): `jim_op1_ucall` checks the levels in service,
   saves them, arms the timer with the budget (400 000 cycles from the audio path; from the main loop 40 M, 100 ms,
   and for `init()` 160 M, 400 ms: a table built at init, E252), masks everything but IVTMR, the hardware error if
   the caller had it (E251) and the way back, keeps the user SP of any call it preempts (E222), and RTIs into the
   module. A return is a stub's EXCPT 15, a fault any other exception taken in user mode or a bus error (below), an
   overrun the timer; each records why, repairs CYCLES and RAISEs the levels back. A call's frame is static, one a level (the audio path's in L1, the
   main loop's in SDRAM), off the caller's stack.
3. **Memory** (E235, E252, E254, E267). The **isolation arena** is two 4 MB pages: SDRAM's last 4 MB (0x03C00000;
   `.slow` ends below it, op1.ld asserts it) and 0x01C00000, the 4 MB above the bulk (bulk.h: 27 MB, was 31;
   docs/memory.md). A data CPLB page is 1 KB, 4 KB, 1 MB or 4 MB, aligned to its size, and entries never overlap (PRM
   rev 2.2 p6-54, p6-63; EXCAUSE 0x27), so the arena is cut to those sizes:
   - the first page's MB 0 in 4 KB pages: page 1 the audio path's context (a 1248-byte user stack at its bottom, its
     exchange above), pages 2-254 modules' **small pages**, pages 0 and 255 **guards** (E331);
   - its MB 1 the main loop's context: a 256 KB user stack at its bottom, its 4 KB exchange, then the **draw window**
     (below);
   - its MB 2-3 and the second page's MB 0-3: six **1 MB pages**; or the second page whole, one 4 MB page.

   **The stacks** (E331, the owner's decision 1 of 2026-12-10). An isolated call runs on the user stack of its level,
   and that stack is its module's only stack limit: `mkjmod` and the loader measure an isolated module's callbacks
   against it (the audio path's for a callback the audio path may make, `JIM_MODFILE_AUDIO_FIELDS`; the main loop's
   for any other), a privileged one's against `JIM_MODFILE_STACKS` (it runs on the core's stack). Each stack sits at
   its context's bottom, and the page below is a guard no module is ever given: a stack run past its end reaches it,
   a miss outside the module's own pages (crash_entry.S), its fault. Nothing is overwritten. The audio path's is
   what its 4 KB page holds beyond the exchange the multitrack needs (eight tracks, two calls a block); the main
   loop's a quarter of MB 1, which leaves the draw window 764 KB (it needs about 100). The main loop's context is
   entry 11 as one 1 MB page in every main-loop call, so the draw window is writable in any of them, not only in a
   drawing call: it holds nothing between calls (each drawing call sets up its canvas, list and working state anew,
   `jim_ui_work_use`, `jim_path_work_use`) and the core checks what a drawing call leaves there after it, as before.

   **A module's memory is pages, taken as needed** (E252). It holds up to six pieces (`JIM_ISOLATE_PAGES`), each
   taken when a state or a bulk doesn't fit one it has, and given back when nothing in it is in use; loaded but placed
   nowhere, it holds none. A piece is:
   - a 4 KB page, for up to 4 KB;
   - small pages in a row (a **run**), for 4 to 16 KB (E267: an analyser's ring), and for a module's static data up
     to 64 KB (E254);
   - a 1 MB page above that; the second arena page's 4 MB whole for more than 1.5 MB;
   - less, when none such is free, as ADR 0013 allows a bulk: up to 64 KB in a run, else 4 KB.

   Up to 128 modules isolated at once (`JIM_ISOLATED_MAX`; 48 until 2026-12-12). **The windows:** entry 11 is the call's context page;
   entries 12 to 15 are four of the module's pages, the four its calls last touched (E379: two until then). A call that touches another of its
   pages takes a miss, and the miss handler (crash_entry.S) puts that page in, in turn; the module's table of pages is
   in the core's write-back page (entry 1, locked), so the handler never misses itself. A miss costs about 170 cycles
   (E267): four windows cover a state and a bulk of three small pages, or a state, static data and two; a run costs a
   miss for each further page a call touches (the reverb's
   59 KB in a run: 23 % more; so a run is chosen only up to 16 KB). An address in none of its pages is its fault.
   Entry 12 is the core's own 1 KB view of the arena. The windows stay after a call: the next call of the same module
   puts in none (E222); the core's exchange is reached through them, put in before it writes there (E236).

   **Static data** (E254). A module's `.data` and `.bss` are in its file's block with its code, which user mode only
   reads. `mkjmod` lays them out apart (32-aligned, after a gap) and says so in the header (requests bit 1,
   `JIM_MODFILE_DATA_APART`); the loader links an isolated module's file a second time with its data and bss in the
   module's own memory (`jim_isolate_statics`, `jim_modfile_link_apart`), kept from its load to its close. A privileged
   module's stay in its block. Every place of a module shares them: per-place memory is still the state.

   **State in L1 isn't possible:** entry 0 is one locked 4 MB page over both L1 data banks and the scratchpad (the
   supervisor stack), and a window inside it would overlap it; splitting entry 0 into pages around a window would take
   about seven more entries out of the ten the miss handler rotates through. The next best is what this is: write-back
   cached SDRAM.
4. **The exchange.** What the module may write, it is handed in the call's context page: `process()`'s outputs (and
   its inputs when in place), `show()`'s text, `save()`'s bytes, `notes()`, ...; the core copies them back, checked
   (lengths, ranges). The descriptor's pointers are checked to lie in the module's block at load.
5. **Requests** (ADR 0020). An isolated module's service tables write each request into the call's queue (in the
   exchange); after the call the core hands them to the services, which post one only if the module's file declared
   the capability it needs, and the reducer decides, as for any module (principle 6). A module no longer loaded has no
   capability, and a call's requests are taken only while its isolation is open (E268).
6. **Drawing** (E234). `draw()` and `visual()` run the UI kit's own code in the module's user mode. The kit writes,
   besides the canvas, only working state reached through core-owned pointers (`path.c`'s shape, halves, band and
   cells; `ui.c`'s record), which the core points into the **draw window** for the call (`jim/gfx_work.h`,
   `jim/ui_work.h`). The module's canvas is a list canvas there (its list begins with a clip to its area). Entry 13
   is the window's whole MB, user-writable (since E331 in every main-loop call, the main loop's stack being in that
   MB; before, for a drawing call only), so the core's work there takes one entry. The kit calls no module code and
   reaches no hardware. Once the call is back,
   the core copies the list into the frame's and checks the copy where the module can't reach it
   (`jim_list_join`, `jim_list_check`: every call's kind and length, every clip, fill and image clamped to the
   module's area, every text ended in its call, every path's words checked and its box rewritten, every image's
   pixels readable memory, never an MMR); in a strip (the frame's list overflowed) the list is checked in the window
   and played. A list the library can't have written marks the module dead. **The worst a module can do on screen
   is draw anything inside its own area, for a frame.**
7. **A fault, an overrun or a bad list** marks the module dead: never entered again (an effect passes its input,
   a source is silent). The main loop names it in the log and on screen ("chef stopped: wrote outside its memory
   (...) at ..., unloaded; the rest plays on") and the loader unloads it.

   **A bus error is a fault too** (E251). An access the bus controller can't complete raises the hardware error
   interrupt (IVHW, level 5), not an exception, and RETI is only near the instruction (PRM rev 2.2 pp. 4-71 to 4-73;
   HWERRCAUSE 0x03, "reserved or uninitialized memory"). Taken in user mode with a call open, it ends the call ("caused
   a bus error near ..."); one found latched at a call's end is taken as that call's and cancelled; a call isn't made
   while one is latched already. Any other cause, or one in supervisor context, goes to the crash report as before. An
   error a handler or a DMA caused while a module's call was open counts as the module's: they can't be told apart.
   A module's own windows are real memory, so its CPLBs already keep it from causing one; this closes the case all
   the same. The async banks' instruction CPLBs lost their user bit: a jump there is a protection exception.
8. **Every kind runs isolated** (E285, E286, E288); the loader refuses none. Until then a tape, a
   mixer, a recorder and a utility couldn't: their core interfaces handed them pointers into the core's state.
   - **The tracks and the album are services** (ADR 0020: `tracks`, `album`), states the module reads. The
     eight-argument `process_tracks` and the flags `JIM_FLAG_TRACKS`, `JIM_FLAG_ALBUM` and `JIM_FLAG_LIVE_LOAD` are
     gone. An isolated multitrack's track buffers are lent in its call's exchange (after the two sound buffers; a
     block of up to 69 frames is one call) and copied to the core's after it; the mixer reads the core's.
   - **A role's big memory is lent** (E286): the multitrack's share and the album's ring are too big for the arena,
     and are already mapped by the rotation (entries 2-9, 4 MB pages, user-readable). The whole 4 MB pages inside
     what a module is lent get CPLB_USER_WR (PRM rev 2.2 Figure 6-24, p6-63) while a call of that module is the one
     being made: `lend_set` at the call's start rewrites the bit of the rotation's valid entries when the range
     differs from the last call's, and the miss handler sets it on a page it maps inside the range. No entry is
     added and no address changes. A page with anything of the core's in it is never lent. On the unit: 24 MB of the
     tape's 27, 4 MB of the album's 6.
   - **A utility's state is its own** (E288): it was a buffer in the core's data (`os.c`), given to whichever
     utility was open. Isolated, it is a page of the arena taken at open and given back at close, with the
     isolated config (the services' isolated tables). The system service's list of modules is the core's copies
     (`jim_system_installed`), not the descriptors.
   - What it costs on the unit: E290, and the table below.
   - **No module in the tree declares privileges** (E289): the last, the sample library's page, waits for the
     samples service's answer over a few `idle()` passes.
9. **A pushed copy** is as any other file: privileged if its manifest says so (E276). E237's `push --privileged`
   (request 15's value 0x7E58) and E275's `push --grant` (0x7E59) are gone; request 15 takes 0x7E57 alone.

### The file's check, before it loads (E250)

A first line in front of the isolation, never the protection itself. The same check runs twice with the same words:
in `tools/mkjmod.py` at every build, and in the loader (`jim_modfile_scan`, core/os/src/modfile.c) on every file,
privileged or isolated. It walks the code from its start, instruction by instruction (PRM rev 2.2, Appendix C), and
refuses a file, naming what and where ("its code: RTI at +0x388"):

| The refusal's words | What was found |
|---|---|
| `its code: NAME at +0x...` | a protected or forbidden instruction: RTI, RTX, RTN, RTE, IDLE, CLI, STI, RAISE, EXCPT, CSYNC, SSYNC, EMUEXCPT, ABORT, TESTSET, FLUSH, FLUSHINV, IFLUSH (anomaly 05000443); or a move, push or pop of USP, SEQSTAT, SYSCFG, RETI, RETX, RETN, RETE, EMUDAT |
| `its code: an address in the processor's registers at +0x...` | a pointer register's high half loaded with 0xFFC0 or more, no relocation on it: an MMR's address as the compiler makes it |
| `its code: a jump, call or loop to outside its code or into an instruction at +0x...` | a branch to anywhere but the start of one of its own instructions (a call of the core is the loader's relocation against an import, nothing else) |
| relocations | out of order or out of the file; a kind the loader doesn't know; one that patches anything but its kind's field; one to an address outside the module, or more than 64 KB into the export it names |
| sections | code, constants, data and bss that don't fit together; the descriptor outside the constants or data |

It can't see an address computed at run time (`P0 = R0; [P0] = R1`, `JUMP (P0)`): user mode and the CPLBs stay the
protection. It stops the plain cases before a module runs and names them for its author. `tools/test_modcheck.py`
(in check.sh) builds 29 bad files; each is refused by both, and by the loader on the unit. `jimos module push` prints
the unit's reason whole (E266).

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
| an empty callback, isolated, from the main loop | 589 (E253; 631-632 before) |
| the same from the audio path, after E253 | 617 at its cheapest, 805 mean in the running test |
| a data miss on one of its own pages (a third page touched) | about 170 (E267) |
| a gain over 128 frames, isolated / direct, min (E236's image) | 1 460-2 950 / 780-880 |
| a draw() with nothing in it, isolated: the window, the check, the join (E236) | 4 000 |
| a draw() of 20 fills, texts and strokes (61 list calls), isolated / direct, min (E236) | 167 500 / 138 700 |
| the FM page drawn (input_radio's `visual`), frame mean: isolated / privileged (E236) | 577-583 us / 442-448 us |
| input_radio's audio, per mille: isolated / privileged (E236) | 13 / 5 |
| **chef** (FM chords through it), per mille of the audio: isolated / privileged | **136 / 136** (E224) |
| the tape, per mille of the processor, isolated / privileged: stopped; playing; overdubbing (E290) | 47-48 / 30-31; 123-124 / 108-114; 164-169 / 146 |
| the mixer; the recorder recording, playing: isolated / privileged (E290) | 22-24 / 11-12; 8, 19 / 2, 13 |

A module's own code runs at full speed: the same instructions from the same cache. What costs is getting in and out,
and, for drawing, the list's check and copy (about 20 % on a heavy page). For chef the difference is under the meter's 1 per mille.

## Consequences

- SAFETY.md S10 (accepted 2026-12-08) is the rule; this ADR the design.
- `.slow` is 4 MB smaller (the arena's first page); the bulk is 4 MB smaller (its second, E235): the tape's tracks
  27 MB, about 39 s of its eight tracks (was 45 s).
- `jimos module push | install | remove | list | info` (tools/jimos_module_loader.py); `grant`, `revoke`,
  `--privileged` and `--grant` are gone (E276) and say so when used.
- The default set runs isolated but for those that can't (E276): the costs below are what ships.
- An isolated module's static data is in its own memory (E254): one copy for every place of it, as privileged. The
  ABI still says a module owns no memory: what a place needs is its state.

## What it doesn't cover yet

- **DMA.** Nothing DMAs into the arena; a service that started DMA for a module would have to check its target.
- **The instruction side:** a module may jump anywhere readable in user mode, including the core's code; it then
  runs that code in user mode, with the same fences. ICPLB user bits could narrow it to its own code.
- **The kinds** above, until their requests are written.
- **Six 1 MB pages** for everything over 16 KB (DCPLB page sizes jump from 4 KB to 1 MB), so six such bulks at
  once; the next gets up to 64 KB in small pages, at a miss a page (E267). The second arena page is the tape's 6 s
  (E255: the owner's trade). More small pages (a 1 MB page cut into 4 KB ones) need only the allocator changed.
- **Misses left** (E236): an audio-path call that preempts a main-loop call reaches its exchange through entry 10
  (about 26 a second with the FM page on screen; none privileged).
