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
3. **Memory.** The **isolation arena** is SDRAM's last 4 MB (0x03C00000; `.slow` ends below it, op1.ld asserts it;
   docs/memory.md). Its first MB in 4 KB pages: page 0 the audio path's context, page 1 the main loop's (each the
   call's exchange, then its user stack: 1 KB audio, 1.5 KB main), pages 2-255 small homes; MB 1-3 big homes or bulk
   (1 MB each). A module's **home** holds its states (a 4 KB page when four places' fit, else a 1 MB page), its bulk
   inside a big home or in a 1 MB page of its own (at most 1 MB: ADR 0013 lets it have less). DCPLB entries 13-15 are
   the call's windows (the context page, the home, the bulk), write-back; entry 12 the core's own 1 KB view of the
   arena. The windows stay after a call: the next call of the same module puts in none (E222).
4. **The exchange.** What the module may write, it is handed in the call's context page: `process()`'s outputs (and
   its inputs when in place), `show()`'s text, `save()`'s bytes, `notes()`, ...; the core copies them back, checked
   (lengths, ranges). The descriptor's pointers are checked to lie in the module's block at load.
5. **Requests.** `config.post` puts a request in the call's queue (in the exchange); the core posts them after the
   call, and the reducer decides, as for any module (principle 6).
6. **Gates.** A drawing call is a gate (`core/os/isolated.def`, `isolate_gates.S`): `EXCPT 14` with the gate's number;
   the call stops at the gate (status SERVICE), the core checks and copies its arguments (`gates.c`: the canvas must be
   the one handed to the call, strings end within 256 bytes, a path's words are copied and checked by `jim_path_check`,
   images and arrays must be readable memory, never an MMR) and draws in supervisor mode, then resumes the module
   (`jim_op1_isolate_resume`). Only during `draw()` and `visual()` (`run_served`): from the audio path, or from any
   other callback, a gate is refused and the module stopped.
7. **A fault, an overrun or a refused gate** marks the module dead: never entered again (an effect passes its input,
   a source is silent). The main loop names it in the log and on screen ("chef stopped: wrote outside its memory
   (...) at ..., unloaded; the rest plays on") and the loader unloads it.
8. **What an isolated module can't be yet:** a tape, a mixer, a recorder or a utility, or have the tracks, album or
   live-load flags (their core interfaces hand it pointers into the core's state); a module importing a denied export
   (below). The loader refuses it, saying it needs privileges and why.

### The exports, isolated (core/os/isolated.def; tools/gen_exports.py checks every name there is an export)

| Status | Exports |
|---|---|
| **pure**: the same function, run in user mode (it reads anything readable and writes only what it's handed) | the C runtime (`__divsi3`, `__modsi3`, `__udivsi3`, `__umodsi3`, `__umulsi3_highpart`, `memcpy`, `memset`); strings (`jim_str_copy`, `_append`, `_equal`, `jim_decimal`, `jim_hex`); DSP and audio (`jim_fft*`, `jim_ifft`, `jim_svf_design`, `_damping`, `jim_blep_norm_for`, `jim_sine_table`, `jim_sine_mix_block_bfin`, `q31_mul_q15_block_bfin`, `jim_sample_*`, `jim_voice*`, `jim_voices_*`, `jim_note_*`, `jim_pitch_*`, `jim_drum_env_*`, `jim_groove_*`); path building (`jim_move`, `jim_line_to`, `jim_curve_to`, `jim_close`, `jim_arc`, `jim_circle`, `jim_rect_path`, `jim_path_check`); lists the module owns (`jim_list_canvas`, `_same`, `_same_rows`, `_bands_make`, `_band_same`); reading the UI kit and names (`jim_ui_count`, `_find`, `_item_at`, `_item_visible`, `_animated`, `_encoder_colour`, `_track_colour`, `_key_name`, `_meter_db`, `_time`, `_page_area`, `_safe`, `_screen`, `_hints_scroll_max`, `_logo_pieces`, `jim_text_width`, `jim_glyph`, `jim_blend`, `jim_key_*`, `jim_encoder_*`) |
| **gate**: the core carries it out, its arguments checked | `jim_fill`, `jim_frame`, `jim_image`, `jim_text`, `jim_stroke`, `jim_fill_path`, `jim_fill_path_solid`, `jim_ui_arrow`, `jim_ui_bar`, `jim_ui_confirm`, `jim_ui_icon`, `jim_ui_icon_shift`, `jim_ui_key_icon`, `jim_ui_logo`, `jim_ui_mark`, `jim_ui_mark_sized`, `jim_ui_note`, `jim_ui_scope` |
| **substitute**: an isolated variant | `jim_path_begin` (with no words: the main context page's 512, not the core's), `jim_path_scratch` (ignored: the filler's cells are the core's to lend) |
| **denied** (privileged only, for now: structures of pointers the core would follow, their checks not written) | `jim_list_play`, `jim_ui_begin`, `jim_ui_big`, `jim_ui_block_draw`, `jim_ui_blocks`, `jim_ui_columns`, `jim_ui_empty`, `jim_ui_help`, `jim_ui_hints`, `jim_ui_list`, `jim_ui_logo_part` |

Services that write the core's state are requests (post) or gates; none writes an MMR for a module.

Drawing: a **gate** each call rather than a list or a window the module writes and the core replays. Measured (E221):
a gate costs about 2 400-3 300 cycles (a jim_ui_note made directly: 55), so a page of ~100 drawing calls costs
about 0.75 ms of a 23.8 ms frame; chef's page, isolated, draws in 5.02 ms against 4.66 ms privileged and keeps the panel's
full 42 frames a second (E224). A buffer the module fills would save the gates' entries but needs every structure
re-validated at replay; the gates were cheaper to make safe and are cheap enough.

## Costs (the unit; core clock 400 MHz; one block of 128 frames = 1.16 M cycles; 1 per mille = 1 160 cycles a block)

| What | Cycles |
|---|---|
| an empty callback, isolated, from the audio path | 729-976 min (E222; varies with the image's layout) |
| the same, called directly | 1 |
| an empty callback, isolated, from the main loop | 687 (738 before E222's lazy windows) |
| a gain over 128 frames, isolated / direct, mean | 3 950 / 1 400-1 880 |
| a gate (jim_ui_note), isolated / direct | 2 400-3 300 / 55 |
| **chef** (FM chords through it), per mille of the audio: isolated / privileged | **136 / 136** (E224) |
| chef's page drawn, mean: isolated / privileged | 5.02 ms / 4.66 ms, 42 frames a second both |

A module's own code runs at full speed: the same instructions from the same cache. What costs is getting in and out,
and gates. For chef the difference is under the meter's 1 per mille.

## Consequences

- SAFETY.md S10 (accepted 2026-12-08) is the rule; this ADR the design.
- `.slow` is 4 MB smaller (the arena): the shared big memory has 4 MB less; the tape and the album get what they got.
- `jimos module install --privileged | grant | revoke | list | info` (tools/jimos_module_loader.py).
- Isolated modules' globals are read-only (writes fault): the ABI already says modules own no memory.

## What it doesn't cover yet

- **Hardware errors** (IVHW: a bus error from a bad address in an allowed page) still go to the crash path. A module
  can't cause one with the CPLBs as they are (its windows are real memory), but this is the next hole to close.
- **DMA.** Nothing DMAs into the arena; a service that started DMA for a module would have to check its target.
- **The instruction side:** a module may jump anywhere readable in user mode, including the core's code; it then
  runs that code in user mode, with the same fences. ICPLB user bits could narrow it to its own code.
- **The denied exports and kinds** above, until their checks or requests are written.
- **Anomaly 05000443** (IFLUSH at a loop's end stalls the core): a static check should refuse IFLUSH in a `.jmod`.
