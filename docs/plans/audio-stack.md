# The stack limit: no overflow on the audio path

**Status:** a plan, proposed 2026-12-08 (the owner chose it from Open-XY's ideas; ADR 0016 uses its numbers). Built
the same day for the image (E200): `tools/check_stack.py` in `scripts/check.sh`; the module part (a `.jmod`'s depth,
the reserve) waits for M8. Answered: no handler pushes RETI, so handlers don't nest (the check fails if one does);
frames are read from the prologues, since the compiler's figure leaves out 60-80 bytes a function on the Blackfin.

## Why

The unit has one stack: 4 KB of scratchpad at `0xFFB00000`, growing down (`platform/op1/op1.ld`, MEMORY). Everything
runs on it, nested:

- the main loop at IVG15 (`crt0.S`): drawing, menus, storage;
- the USB start-of-frame interrupt at IVG10 (`usb.c`);
- the audio interrupt at IVG11 (`audio_op1.c`), which calls every module's `process()`;
- a fault's handler (`crash_entry.S`).

IVG10 outranks IVG11, so at the worst moment the stack holds the main loop's deepest call, then the audio
interrupt's, then USB's on top. Nothing checks that this fits. Today we only see it afterwards: the painted stack's
"least free" (`stack_free`, `platform/op1/src/os_main.c`), which fell to 324 bytes with the stack utility open before
its fix (ADR 0015). An overflow inside the audio interrupt writes over L1 data below the stack, the worst kind of
crash to find. Modules from outside (ADR 0016) make it worse: their depth is unknown until checked.

## What we build

`tools/check_stack.py`, run by `scripts/check.sh` on the Blackfin build:

1. **Every function's frame.** Compile the Blackfin build with `-fcallgraph-info=su` (GCC 10 and later; we use 14.2):
   each unit writes its functions' stack use and calls. It changes no generated code (2026-12-08: `gears.c` compiled
   both ways, same code, 0.168 s against 0.170 s); that is checked once, and again whenever the compiler changes, not
   on every build.
2. **Fast:** the checker reads only the call-graph files that changed since its last run (about 14 KB a unit), so a
   check after a small edit costs milliseconds. The first build with the flag rebuilds everything once.
3. **The call graph**, from those files, joined across units.
4. **The roots:** the main loop, each interrupt handler, the crash handler.
5. **Calls through pointers.** The audio path calls modules through `jim_module` fields. A call through a module
   field counts as the deepest of every module's function in that field (every `process`, every `handle_event`...),
   found from the descriptors. Any other call through a pointer must be listed, with its possible targets, in
   `tools/stack_calls.json`; an unlisted one fails the check, naming the call.
6. **No recursion** under an interrupt root: a cycle fails, naming it. (The main loop may recurse only where listed,
   with a bound.)
7. **Assembly** counts by the stack it declares ([assembly-rules.md](assembly-rules.md)).
8. **The total:** the main loop's deepest + the audio interrupt's + USB's + the registers each interrupt saves, which
   must leave at least the margin we keep (400 bytes, docs/drawing.md). A failure prints the deepest path of each root,
   frame by frame.
9. **Checked against the unit.** The static figure must be at least what the unit measured (its least free): if the
   unit ever used more than the check says is possible, the check missed something, and that is a bug in the check.

## For modules

`jimos module build` (ADR 0016) runs the same analysis over the module alone and writes each audio callback's depth
into the `.jmod` header. The core reserves a fixed depth for whatever a module's audio callbacks call; the loader
refuses a module deeper than that, with the reason. That reserve becomes part of the module ABI, written into
`jim/module.h`.

## Open questions

- Whether any code lowers the interrupt mask in the main loop so that IVG11 can't nest at some depth (which would
  lower the worst case); the check assumes it always can.
- Whether IVG10 and IVG11 handlers ever re-enable nesting within themselves.
- The exception and NMI paths: they run on the same stack and must fit too, though the unit is already failing then.

## Done when

`scripts/check.sh` fails a build whose worst case doesn't fit, names the path, and its figure sits above the unit's
measured least free on a heavy project.
